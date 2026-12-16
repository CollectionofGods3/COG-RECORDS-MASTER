#pragma once
#include <atomic>

namespace apex::engine
{
// Internal control-flow marker. Never thrown across the public engine boundary.
struct Cancelled {};
inline void checkCancelled (const std::atomic<bool>* flag)
{
    if (flag != nullptr && flag->load (std::memory_order_relaxed)) throw Cancelled {};
}
} // namespace apex::engine
