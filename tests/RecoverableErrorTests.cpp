// EXIT inside a RecoverableScope unwinds to the caller instead of closing the process, with the
// emulator's fault handler installed: on Windows that handler is called for every C++ throw.

#include "common/assert.h"
#include "common/hostException.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

namespace {

void Check(bool value, const char *message) {
  if (!value) {
    std::fprintf(stderr, "RecoverableErrorTests: failed: %s\n", message);
    std::abort();
  }
}

int g_faults = 0;

bool CountFaults(const Common::HostException::ExceptionInfo & /*info*/) {
  g_faults++;
  return false;
}

struct CountDestruction {
  int *count;
  ~CountDestruction() { (*count)++; }
};

void FailBelow(int depth, int *destroyed) {
  const CountDestruction guard{destroyed};
  std::vector<std::string> owned(8, std::string(64, 'x'));
  if (depth == 0) {
    EXIT("shader %u has opcode 0x%02x", 7u, 0x2eu);
  }
  FailBelow(depth - 1, destroyed);
  owned.clear();
}

template <typename Fn> std::string Catch(Fn &&fn) {
  try {
    const Common::RecoverableScope scope;
    fn();
  } catch (const Common::RecoverableError &error) {
    return error.what();
  }
  return {};
}

void TestUnwindsWithReason() {
  int destroyed = 0;
  const auto text = Catch([&] { FailBelow(20, &destroyed); });
  Check(text.find("shader 7 has opcode 0x2e in ") != std::string::npos, "the reason was lost");
  Check(destroyed == 21, "a frame was not unwound");
  Check(!Common::RecoverableScope::IsActive(), "the scope outlived its block");
  Check(!Catch([] { EXIT_NOT_IMPLEMENTED(1 + 1 == 2); }).empty(), "EXIT_NOT_IMPLEMENTED closed the process");
  Check(!Catch([] { EXIT_IF(1 + 1 == 2); }).empty(), "EXIT_IF closed the process");
  Check(Catch([] { EXIT_IF(1 + 1 == 3); }).empty(), "a passing check was reported");
}

void TestScopesNest() {
  const auto outer = Catch([] {
    const auto inner = Catch([] { EXIT("inner"); });
    Check(inner.starts_with("inner in "), "the inner scope did not catch its failure");
    Check(Common::RecoverableScope::IsActive(), "the inner scope ended the outer one");
    {
      const Common::FatalScope fatal;
      Check(!Common::RecoverableScope::IsActive(), "FatalScope left the scope active");
    }
    Check(Common::RecoverableScope::IsActive(), "FatalScope did not restore the scope");
    EXIT("outer");
  });
  Check(outer.starts_with("outer in "), "the outer scope did not catch its failure");
}

void TestScopesBelongToTheirThread() {
  const Common::RecoverableScope scope;
  bool other = true;
  std::thread([&] { other = Common::RecoverableScope::IsActive(); }).join();
  Check(!other, "a scope reached another thread");
}

void TestRepeatedFailures() {
  int destroyed = 0;
  for (int i = 0; i < 20000; i++) {
    Check(!Catch([&] { FailBelow(3, &destroyed); }).empty(), "a repeated failure was not caught");
  }
  Check(destroyed == 80000, "a repeated failure skipped a destructor");
}

} // namespace

int main() {
  Check(Common::HostException::InstallHandler(CountFaults), "the fault handler was not installed");
  TestUnwindsWithReason();
  TestScopesNest();
  TestScopesBelongToTheirThread();
  TestRepeatedFailures();
  Check(g_faults == 0, "a C++ exception reached the fault handler as a fault");
  std::puts("RecoverableErrorTests: all cases passed");
  return 0;
}
