#include "common/assert.h"

#include "common/subsystems.h"
#include "kytyGitVersion.h"

#include <cstdio>
#include <cstdlib>
#include <fmt/format.h>
#include <string>

#if KYTY_PLATFORM == KYTY_PLATFORM_WINDOWS
#include <windows.h> // IWYU pragma: keep
#endif

namespace Common {

// A failure that follows the host running out of memory rarely says so itself: a driver call
// fails, an allocation returns nothing. The numbers at the moment of the report tell them apart.
static std::string HostMemoryLine() {
#if KYTY_PLATFORM == KYTY_PLATFORM_WINDOWS
	MEMORYSTATUSEX status {};
	status.dwLength = sizeof(status);
	if (GlobalMemoryStatusEx(&status) == 0) {
		return {};
	}
	const auto left  = static_cast<unsigned long long>(status.ullAvailPageFile) >> 20u;
	const auto limit = static_cast<unsigned long long>(status.ullTotalPageFile) >> 20u;
	const auto ram   = static_cast<unsigned long long>(status.ullAvailPhys) >> 20u;
	auto line = fmt::format("Host memory: Windows has {} MB left to hand out of {} MB (RAM plus "
	                        "paging file); {} MB of RAM is free\n",
	                        left, limit, ram);
	if (left < 2048 || left < limit / 20) {
		line += "Host memory is nearly used up, which is the likely cause: close other programs, "
		        "or let Windows manage the paging file size.\n";
	}
	return line;
#else
	return {};
#endif
}

[[noreturn]] static void DbgReport(const char* title, std::string_view text, const char* file,
                                   int line) {
	if (RecoverableScope::IsActive()) {
		throw RecoverableError(fmt::format("{} in {}:{}", text, file, line));
	}
	Log::WriteToConsoleAndLog(fmt::format("--- Build ---\n{}\n{}\n{} in {}:{}\n{}",
	                                      KYTY_BUILD_LABEL, title, text, file, line,
	                                      HostMemoryLine()));
	Subsystems::EmergencyShutdownActive();
	std::fflush(nullptr);
	std::_Exit(321);
}

void DbgExitIfHandler(const char* expr, const char* file, int line) {
	DbgReport("--- Fatal Error ---", fmt::format("Error: condition ({}) is true", expr), file,
	          line);
}

void DbgNotImplementedHandler(const char* expr, const char* file, int line) {
	DbgReport("--- Fatal Error ---", fmt::format("Not implemented ({})", expr), file, line);
}

void DbgExitHandler(const char* file, int line, std::string_view text) {
	DbgReport("--- Error ---", text, file, line);
}

} // namespace Common
