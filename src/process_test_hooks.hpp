#pragma once

#include <cstddef>

namespace nox::detail {

enum class ProcessFailurePoint {
    pipe,
    file_actions_init,
    file_actions_adddup2,
    spawn,
    fcntl,
    poll,
    read,
    waitpid
};

#if defined(NOX_ENABLE_PROCESS_TEST_HOOKS)
void fail_on_call(ProcessFailurePoint point, std::size_t call_number, int error_code);
void clear_failure();
int failure_for(ProcessFailurePoint point) noexcept;
#endif

} // namespace nox::detail