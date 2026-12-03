// ftpd is a server implementation based on the following:
// - RFC  959 (https://tools.ietf.org/html/rfc959)
// - RFC 3659 (https://tools.ietf.org/html/rfc3659)
// - suggested implementation details from https://cr.yp.to/ftp/filesystem.html
// - Deflate transmission mode for FTP
//   (https://tools.ietf.org/html/draft-preston-ftpext-deflate-04)
//
// Copyright (C) 2024 Michael Theall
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
// along with this program.  If not, see <https://www.gnu.org/licenses/>.

#include "log.h"

#include "platform.h"

#ifndef CLASSIC
#include <imgui.h>
#endif

#if defined(__3DS__) && !defined(CLASSIC)
#include <3ds.h>
#endif

#include <algorithm>
#include <mutex>
#include <ranges>
#include <vector>

namespace
{
#ifdef __3DS__
/// \brief Maximum number of log messages to keep
constexpr auto MAX_LOGS = 250;
#else
/// \brief Maximum number of log messages to keep
constexpr auto MAX_LOGS = 10000;
#endif

#ifdef CLASSIC
bool s_logUpdated = true;
#endif

/// \brief Message prefix
static char const *const s_prefix[] = {
    [DEBUG]    = "[DEBUG]",
    [INFO]     = "[INFO]",
    [ERROR]    = "[ERROR]",
    [COMMAND]  = "[COMMAND]",
    [RESPONSE] = "[RESPONSE]",
};

/// \brief Log message
struct Message
{
	/// \brief Parameterized constructor
	/// \param level_ Log level
	/// \param message_ Log message
	Message (LogLevel const level_, std::string message_)
	    : level (level_), message (std::move (message_))
	{
	}

	/// \brief Log level
	LogLevel level;
	/// \brief Log message
	std::string message;
};

/// \brief Log messages
std::vector<Message> s_messages;

#ifndef __NDS__
/// \brief Log lock
platform::Mutex s_lock;
#endif

#if defined(__3DS__) && !defined(CLASSIC)
/// \brief Whether the log view sticks to the newest line (X turns it back on)
bool s_follow = true;
/// \brief Frames L or R has been held
unsigned s_scrollFrames = 0;
#endif
}

void drawLog ()
{
#ifndef __NDS__
	auto const lock = std::scoped_lock (s_lock);
#endif

#ifdef CLASSIC
	if (!s_logUpdated)
		return;

	s_logUpdated = false;
#endif

	auto const maxLogs =
#ifdef CLASSIC
	    g_logConsole.windowHeight;
#else
	    MAX_LOGS;
#endif

	[[maybe_unused]] std::size_t erased = 0;
	if (s_messages.size () > static_cast<unsigned> (maxLogs))
	{
		erased            = s_messages.size () - maxLogs;
		auto const begin = std::begin (s_messages);
		auto const end   = std::next (begin, erased);
		s_messages.erase (begin, end);
	}

#ifdef CLASSIC
	char const *const s_colors[] = {
	    [DEBUG]    = "\x1b[33;1m", // yellow
	    [INFO]     = "\x1b[37;1m", // white
	    [ERROR]    = "\x1b[31;1m", // red
	    [COMMAND]  = "\x1b[32;1m", // green
	    [RESPONSE] = "\x1b[36;1m", // cyan
	};

	auto it = std::begin (s_messages);
	if (s_messages.size () > static_cast<unsigned> (g_logConsole.windowHeight))
		it = std::next (it, s_messages.size () - g_logConsole.windowHeight);

	consoleSelect (&g_logConsole);
	while (it != std::end (s_messages))
	{
		std::fputs (s_colors[it->level], stdout);
		std::fputs (it->message.c_str (), stdout);
		++it;
	}
	std::fflush (stdout);
	s_messages.clear ();
#else
	ImVec4 const s_colors[] = {
	    [DEBUG]    = ImVec4 (1.0f, 1.0f, 0.4f, 1.0f),          // yellow
	    [INFO]     = ImGui::GetStyleColorVec4 (ImGuiCol_Text), // normal
	    [ERROR]    = ImVec4 (1.0f, 0.4f, 0.4f, 1.0f),          // red
	    [COMMAND]  = ImVec4 (0.4f, 1.0f, 0.4f, 1.0f),          // green
	    [RESPONSE] = ImVec4 (0.4f, 1.0f, 1.0f, 1.0f),          // cyan
	};

	for (auto const &message : s_messages)
	{
		ImGui::PushStyleColor (ImGuiCol_Text, s_colors[message.level]);
		ImGui::TextUnformatted (s_prefix[message.level]);
		ImGui::SameLine ();
		ImGui::TextUnformatted (message.message.c_str ());
		ImGui::PopStyleColor ();
	}

#ifdef __3DS__
	// L/ZL scrolls up and stops following new lines, R/ZR scrolls down,
	// X follows the newest lines again. While a menu or popup is open the
	// buttons belong to it instead.
	if (!ImGui::IsPopupOpen ("", ImGuiPopupFlags_AnyPopupId))
	{
		auto const held = hidKeysHeld ();
		auto const up   = (held & (KEY_L | KEY_ZL)) != 0;
		auto const down = (held & (KEY_R | KEY_ZR)) != 0;

		if (hidKeysDown () & KEY_X)
			s_follow = true;

		if (up)
			s_follow = false;

		auto const line = ImGui::GetTextLineHeightWithSpacing ();
		auto scrollY    = ImGui::GetScrollY ();

		// old lines dropped off the top: keep the lines being read in place
		if (!s_follow)
			scrollY -= erased * line;

		if (up != down)
		{
			// a line per press; held, it waits a moment and then speeds up
			++s_scrollFrames;
			float step = 0.0f;
			if (s_scrollFrames == 1)
				step = line;
			else if (s_scrollFrames > 15)
				step = line * std::min (4.0f, 0.25f + (s_scrollFrames - 15) / 30.0f);

			scrollY += up ? -step : step;
		}
		else
			s_scrollFrames = 0;

		if (!s_follow)
			ImGui::SetScrollY (std::clamp (scrollY, 0.0f, ImGui::GetScrollMaxY ()));
	}

	if (s_follow)
		ImGui::SetScrollHereY (1.0f);
	else
	{
		// say why the view is not moving, and how to make it follow again
		char const *const hint = "Paused - X: follow";
		auto const size        = ImGui::CalcTextSize (hint);
		auto const pad         = ImGui::GetStyle ().FramePadding;
		auto const pos         = ImGui::GetWindowPos ();
		auto const wsize       = ImGui::GetWindowSize ();
		auto const p1 = ImVec2 (pos.x + wsize.x - size.x - 3 * pad.x - ImGui::GetStyle ().ScrollbarSize,
		    pos.y + wsize.y - size.y - 3 * pad.y);
		auto const p2          = ImVec2 (p1.x + size.x + 2 * pad.x, p1.y + size.y + 2 * pad.y);
		auto const draw        = ImGui::GetForegroundDrawList ();
		draw->AddRectFilled (p1, p2, ImGui::GetColorU32 (ImGuiCol_PopupBg), pad.y);
		draw->AddRect (p1, p2, ImGui::GetColorU32 (ImGuiCol_Border), pad.y);
		draw->AddText (ImVec2 (p1.x + pad.x, p1.y + pad.y), ImGui::GetColorU32 (ImGuiCol_Text), hint);
	}
#else
	// auto-scroll if scroll bar is at end
	if (ImGui::GetScrollY () >= ImGui::GetScrollMaxY ())
		ImGui::SetScrollHereY (1.0f);
#endif
#endif
}

#ifndef CLASSIC
std::string getLog ()
{
#ifndef __NDS__
	auto const lock = std::scoped_lock (s_lock);
#endif

	if (s_messages.empty ())
		return {};

	std::vector<Message const *> stack;
	stack.reserve (s_messages.size ());

	std::size_t size = 0;
	for (auto const &msg : s_messages | std::views::reverse)
	{
		if (size + msg.message.size () > 1024 * 1024)
			break;

		size += msg.message.size ();
		stack.emplace_back (&msg);
	}

	std::string log;
	log.reserve (size);

	for (auto const &msg : stack | std::views::reverse)
		log += msg->message;

	return log;
}
#endif

void debug (char const *const fmt_, ...)
{
#ifndef NDEBUG
	va_list ap;

	va_start (ap, fmt_);
	addLog (DEBUG, fmt_, ap);
	va_end (ap);
#else
	(void)fmt_;
#endif
}

void info (char const *const fmt_, ...)
{
	va_list ap;

	va_start (ap, fmt_);
	addLog (INFO, fmt_, ap);
	va_end (ap);
}

void error (char const *const fmt_, ...)
{
	va_list ap;

	va_start (ap, fmt_);
	addLog (ERROR, fmt_, ap);
	va_end (ap);
}

void command (char const *const fmt_, ...)
{
	va_list ap;

	va_start (ap, fmt_);
	addLog (COMMAND, fmt_, ap);
	va_end (ap);
}

void response (char const *const fmt_, ...)
{
	va_list ap;

	va_start (ap, fmt_);
	addLog (RESPONSE, fmt_, ap);
	va_end (ap);
}

void addLog (LogLevel const level_, char const *const fmt_, va_list ap_)
{
#ifdef NDEBUG
	if (level_ == DEBUG)
		return;
#endif

#ifndef __NDS__
	thread_local
#endif
	    static char buffer[1024];

	std::vsnprintf (buffer, sizeof (buffer), fmt_, ap_);

#ifndef __NDS__
	auto const lock = std::scoped_lock (s_lock);
#endif
#ifndef NDEBUG
	// std::fprintf (stderr, "%s", s_prefix[level_]);
	// std::fputs (buffer, stderr);
#endif
	s_messages.emplace_back (level_, buffer);
#ifdef CLASSIC
	s_logUpdated = true;
#endif
}

void addLog (LogLevel const level_, std::string_view const message_)
{
#ifdef NDEBUG
	if (level_ == DEBUG)
		return;
#endif

	auto msg = std::string (message_);
	for (auto &c : msg)
	{
		// replace nul-characters with ? to avoid truncation
		if (c == '\0')
			c = '?';
	}

#ifndef __NDS__
	auto const lock = std::scoped_lock (s_lock);
#endif
#ifndef NDEBUG
	// std::fprintf (stderr, "%s", s_prefix[level_]);
	// std::fwrite (msg.data (), 1, msg.size (), stderr);
#endif
	s_messages.emplace_back (level_, msg);
#ifdef CLASSIC
	s_logUpdated = true;
#endif
}
