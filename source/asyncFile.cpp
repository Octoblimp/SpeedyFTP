// SpeedyFTP
// Copyright (C) 2026 Octoblimp
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program.  If not, see <http://www.gnu.org/licenses/>.

#ifndef __NDS__

#include "asyncFile.h"

#include "log.h"

#include <algorithm>
#include <cassert>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <new>

namespace
{
#ifdef __3DS__
/// \brief Bytes per chunk; the SD card is quickest with large writes
constexpr std::size_t CHUNK_SIZE = 256 * 1024;
/// \brief Chunks in the ring (2 MiB: several seconds of 3DS Wi-Fi)
constexpr std::size_t CHUNK_COUNT = 8;
#else
constexpr std::size_t CHUNK_SIZE  = 512 * 1024;
constexpr std::size_t CHUNK_COUNT = 8;
#endif
}

///////////////////////////////////////////////////////////////////////////
AsyncFile::~AsyncFile ()
{
	if (!m_thread.started ())
		return;

	release ();
	m_thread.join ();
}

void AsyncFile::release ()
{
	{
		auto const lock = std::scoped_lock (m_mutex);
		if (m_write)
		{
			// keep what was received: an interrupted upload can be resumed
			// with REST, so the bytes that arrived must reach the file
			if (!m_end)
			{
				commitLocked ();
				m_end = true;
			}
		}
		else
			m_stop = true;
	}

	m_cv.notify_all ();
}

bool AsyncFile::exited ()
{
	auto const lock = std::scoped_lock (m_mutex);
	return m_exited;
}

AsyncFile::AsyncFile (bool const write_) : m_write (write_)
{
}

std::unique_ptr<AsyncFile> AsyncFile::create (fs::File &file_, bool const write_)
{
	auto file = std::unique_ptr<AsyncFile> (new (std::nothrow) AsyncFile (write_));
	if (!file)
		return nullptr;

	// several transfers at once each want a ring: when memory runs short the
	// caller does plain file I/O instead of failing the transfer
	file->m_chunks.reserve (CHUNK_COUNT);
	file->m_sizes.resize (CHUNK_COUNT, 0);
	for (std::size_t i = 0; i < CHUNK_COUNT; ++i)
	{
		auto chunk = std::unique_ptr<char[]> (new (std::nothrow) char[CHUNK_SIZE]);
		if (!chunk)
			return nullptr;
		file->m_chunks.emplace_back (std::move (chunk));
	}

	file->m_file = std::move (file_);
	// whole chunks go straight to the file; no extra stdio copy is needed
	file->m_file.setBufferSize (CHUNK_SIZE);
	auto const p = file.get ();
	file->m_thread = platform::Thread ([p] () { p->threadFunc (); });
	if (!file->m_thread.started ())
	{
		file_ = std::move (file->m_file);
		return nullptr;
	}

	return file;
}

///////////////////////////////////////////////////////////////////////////
std::make_signed_t<std::size_t> AsyncFile::read (IOBuffer &buffer_)
{
	assert (!m_write);
	assert (buffer_.freeSize () > 0);

	std::size_t chunkSize;
	{
		auto const lock = std::scoped_lock (m_mutex);
		if (m_queued == 0)
		{
			if (m_error)
			{
				errno = m_error;
				return -1;
			}

			if (m_end)
				return 0;

			errno = EWOULDBLOCK;
			return -1;
		}

		chunkSize = m_sizes[m_netIdx];
	}

	// chunk m_netIdx belongs to this side until it is handed back
	auto const size = std::min (buffer_.freeSize (), chunkSize - m_netOffset);
	std::memcpy (buffer_.freeArea (), m_chunks[m_netIdx].get () + m_netOffset, size);
	buffer_.markUsed (size);
	m_netOffset += size;

	if (m_netOffset == chunkSize)
	{
		{
			auto const lock = std::scoped_lock (m_mutex);
			m_netIdx    = (m_netIdx + 1) % CHUNK_COUNT;
			m_netOffset = 0;
			--m_queued;
		}
		m_cv.notify_one ();
	}

	return size;
}

std::make_signed_t<std::size_t> AsyncFile::write (IOBuffer &buffer_)
{
	assert (m_write);
	assert (buffer_.usedSize () > 0);

	{
		auto const lock = std::scoped_lock (m_mutex);
		if (m_error)
		{
			errno = m_error;
			return -1;
		}

		// chunk m_netIdx is free only while the worker is not holding all of them
		if (m_queued == CHUNK_COUNT)
		{
			errno = EWOULDBLOCK;
			return -1;
		}
	}

	auto const size = std::min (buffer_.usedSize (), CHUNK_SIZE - m_netOffset);
	std::memcpy (m_chunks[m_netIdx].get () + m_netOffset, buffer_.usedArea (), size);
	buffer_.markFree (size);
	m_netOffset += size;

	if (m_netOffset == CHUNK_SIZE)
	{
		{
			auto const lock = std::scoped_lock (m_mutex);
			commitLocked ();
		}
		m_cv.notify_one ();
	}

	return size;
}

int AsyncFile::finish ()
{
	assert (m_write);

	bool notify = false;
	{
		auto const lock = std::scoped_lock (m_mutex);
		if (!m_end)
		{
			commitLocked ();
			m_end  = true;
			notify = true;
		}
		else if (m_done || m_error)
		{
			if (m_error)
			{
				errno = m_error;
				return -1;
			}
			return 1;
		}
	}

	if (notify)
		m_cv.notify_one ();

	return 0;
}

void AsyncFile::commitLocked ()
{
	if (m_netOffset == 0)
		return;

	assert (m_queued < CHUNK_COUNT);
	m_sizes[m_netIdx] = m_netOffset;
	m_netIdx          = (m_netIdx + 1) % CHUNK_COUNT;
	m_netOffset       = 0;
	++m_queued;
}

///////////////////////////////////////////////////////////////////////////
void AsyncFile::threadFunc ()
{
	if (m_write)
		writeLoop ();
	else
		readLoop ();

	auto const lock = std::scoped_lock (m_mutex);
	m_exited        = true;
}

void AsyncFile::readLoop ()
{
	while (true)
	{
		std::size_t idx;
		{
			auto lock = std::unique_lock (m_mutex);
			m_cv.wait (lock, [this] () { return m_stop || m_queued < CHUNK_COUNT; });
			if (m_stop)
				return;

			idx = m_workerIdx;
		}

		auto const rc = m_file.read (m_chunks[idx].get (), CHUNK_SIZE);

		auto const lock = std::scoped_lock (m_mutex);
		if (rc <= 0)
		{
			if (rc < 0)
				m_error = errno ? errno : EIO;
			m_end = true;
			return;
		}

		m_sizes[idx] = rc;
		m_workerIdx  = (m_workerIdx + 1) % CHUNK_COUNT;
		++m_queued;
	}
}

void AsyncFile::writeLoop ()
{
	while (true)
	{
		std::size_t idx;
		std::size_t size;
		{
			auto lock = std::unique_lock (m_mutex);
			m_cv.wait (lock, [this] () { return m_queued > 0 || m_end; });
			if (m_queued == 0)
				break; // m_end and nothing left to write

			idx  = m_workerIdx;
			size = m_sizes[idx];
		}

		// after an error the rest is dropped, but chunks are still handed
		// back so the network side never waits on a dead worker
		bool failed;
		{
			auto const lock = std::scoped_lock (m_mutex);
			failed          = m_error != 0;
		}

		if (!failed && !m_file.writeAll (m_chunks[idx].get (), size))
		{
			auto const err = errno ? errno : EIO;
			error ("write: %s\n", std::strerror (err));

			auto const lock = std::scoped_lock (m_mutex);
			m_error         = err;
		}

		auto const lock = std::scoped_lock (m_mutex);
		m_workerIdx     = (m_workerIdx + 1) % CHUNK_COUNT;
		--m_queued;
	}

	int err = 0;
	if (m_file && std::fflush (m_file) != 0)
		err = errno ? errno : EIO;
	m_file.close ();

	auto const lock = std::scoped_lock (m_mutex);
	if (err && !m_error)
		m_error = err;
	m_done = true;
}

#endif
