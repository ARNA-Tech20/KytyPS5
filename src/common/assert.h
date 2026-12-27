#ifndef KYTY_COMMON_ASSERT_H_
#define KYTY_COMMON_ASSERT_H_

#include "common/common.h"
#include "common/logging/log.h"

#include <exception>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace Common {

// ArnaSX: what EXIT and its relatives throw while a RecoverableScope is alive on the thread, in
// place of closing the process. The text is the report's, with file and line.
class RecoverableError: public std::runtime_error {
public:
	using std::runtime_error::runtime_error;
};

// Marks work the caller can give up on, like translating one shader. Scopes nest and count for
// the current thread only.
class RecoverableScope {
public:
	RecoverableScope() { s_depth++; }
	~RecoverableScope() { s_depth--; }

	// A second failure while the first one unwinds comes from a destructor and cannot be thrown.
	[[nodiscard]] static bool IsActive() { return s_depth > 0 && std::uncaught_exceptions() == 0; }

	KYTY_CLASS_NO_COPY(RecoverableScope);

private:
	friend class FatalScope;
	static inline thread_local int s_depth = 0;
};

// Restores the closing behavior inside a scope, for code that cannot be unwound through, like a
// fault handler that interrupted the work.
class FatalScope {
public:
	FatalScope(): m_outer(std::exchange(RecoverableScope::s_depth, 0)) {}
	~FatalScope() { RecoverableScope::s_depth = m_outer; }

	KYTY_CLASS_NO_COPY(FatalScope);

private:
	int m_outer;
};

[[noreturn]] void DbgExitHandler(char const* file, int line, std::string_view text);
[[noreturn]] void DbgExitIfHandler(char const* expr, char const* file, int line);
[[noreturn]] void DbgNotImplementedHandler(char const* expr, char const* file, int line);

} // namespace Common

#ifndef KYTY_FINAL
#define EXIT_IF(x) ((x) ? Common::DbgExitIfHandler(#x, __FILE__, __LINE__) : (void)0)
#else
#define EXIT_IF(x) ((void)(false && (x)))
#endif
#define EXIT(...) Common::DbgExitHandler(__FILE__, __LINE__, ::fmt::sprintf(__VA_ARGS__))
#define EXIT_NOT_IMPLEMENTED(x)                                                                    \
	((x) ? Common::DbgNotImplementedHandler(#x, __FILE__, __LINE__) : (void)0)

#endif /* KYTY_COMMON_ASSERT_H_ */
