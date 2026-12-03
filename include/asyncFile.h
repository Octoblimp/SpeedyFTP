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

#pragma once

#ifndef __NDS__

#include "fs.h"
#include "ioBuffer.h"
#include "platform.h"

#include <condition_variable>
#include <cstddef>
#include <memory>
#include <mutex>
#include <type_traits>
#include <vector>

/// \brief File whose disk I/O runs on its own thread
///
/// Storage on the consoles (the 3DS SD card above all) can take hundreds of
/// milliseconds for a single write. Done on the network thread, that time is
/// time nobody reads the data socket: the TCP window fills, the client stops
/// sending and backs off, and the transfer rate falls to 0 B/s before it
/// climbs back up. Here the network thread only copies into (or out of) a
/// ring of large chunks; a worker thread moves whole chunks to and from the
/// file. Neither side of the network thread ever waits on the disk.
class AsyncFile
{
public:
	~AsyncFile ();

	/// \brief Wrap an open file
	/// \param file_ File, already positioned (REST)
	/// \param write_ Whether the file is written (STOR/APPE) or read (RETR)
	/// \returns nullptr, leaving file_ untouched, when the buffers or the
	///          worker thread cannot be had (many parallel transfers)
	static std::unique_ptr<AsyncFile> create (fs::File &file_, bool write_);

	/// \brief Read buffered file data into buffer_'s free area (RETR)
	/// \returns bytes copied, 0 at end of file, -1 with errno set on error
	///          (EWOULDBLOCK when the worker has not read ahead yet)
	std::make_signed_t<std::size_t> read (IOBuffer &buffer_);

	/// \brief Queue buffer_'s used area to be written (STOR)
	/// \returns bytes taken, -1 with errno set on error
	///          (EWOULDBLOCK when every chunk is waiting for the disk)
	std::make_signed_t<std::size_t> write (IOBuffer &buffer_);

	/// \brief Finish writing: queue the last chunk, flush and close (STOR)
	/// \returns 1 when everything is on disk, 0 while still writing,
	///          -1 with errno set on error
	int finish ();

	/// \brief Let go without waiting: a write keeps what was received and
	/// finishes in the background, a read stops. Poll exited() before destroying.
	void release ();

	/// \brief Whether the worker thread has returned (destroying is then instant)
	bool exited ();

private:
	AsyncFile (bool write_);

	/// \brief Worker thread entry point
	void threadFunc ();
	/// \brief Worker loop for reads
	void readLoop ();
	/// \brief Worker loop for writes
	void writeLoop ();
	/// \brief Hand the chunk being filled to the worker (write mode); lock held
	void commitLocked ();

	/// \brief File
	fs::File m_file;
	/// \brief Whether the file is written
	bool const m_write;

	/// \brief Chunk storage
	std::vector<std::unique_ptr<char[]>> m_chunks;
	/// \brief Bytes held by each chunk
	std::vector<std::size_t> m_sizes;

	/// \brief Index of the chunk the worker uses next (read: fills, write: writes out)
	std::size_t m_workerIdx = 0;
	/// \brief Index of the chunk the network side uses next (read: drains, write: fills)
	std::size_t m_netIdx = 0;
	/// \brief Bytes of chunk m_netIdx already consumed (read mode) or filled (write mode)
	std::size_t m_netOffset = 0;
	/// \brief Chunks handed over and not yet taken by the other side
	std::size_t m_queued = 0;

	/// \brief Read: end of file reached; write: finish() asked for
	bool m_end = false;
	/// \brief Write: everything flushed and the file closed
	bool m_done = false;
	/// \brief Worker should stop now
	bool m_stop = false;
	/// \brief Worker thread has returned
	bool m_exited = false;
	/// \brief First error seen by the worker (errno value)
	int m_error = 0;

	/// \brief Guards the fields above that both threads touch
	std::mutex m_mutex;
	/// \brief Wakes the worker
	std::condition_variable m_cv;

	/// \brief Worker thread
	platform::Thread m_thread;
};

#endif
