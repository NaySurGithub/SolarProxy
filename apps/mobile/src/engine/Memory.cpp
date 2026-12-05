#include "solar/mobile/engine/Memory.h"

#include "solar/core/JsonWriter.h"

#include <atomic>
#include <fstream>

#if defined(__ANDROID__) || defined(__GLIBC__)
#include <malloc.h>
#endif

#if defined(__APPLE__)
#include <mach/mach.h>
#include <malloc/malloc.h>
#endif

#if !defined(_WIN32)
#include <unistd.h>
#endif

namespace solar::mobile {
namespace {

constexpr uint64_t kMegabyte = 1024 * 1024;

std::atomic<int64_t> memoryBudget{0};

struct MemoryFigures {
    uint64_t heapAllocated = 0;
    uint64_t heapReserved = 0;
    uint64_t resident = 0;
};

MemoryFigures measure() {
    MemoryFigures figures;
#if defined(__ANDROID__) || defined(__GLIBC__)
    const auto info = mallinfo();
    figures.heapAllocated = static_cast<uint64_t>(static_cast<unsigned int>(info.uordblks));
    figures.heapReserved = static_cast<uint64_t>(static_cast<unsigned int>(info.arena)) +
                           static_cast<uint64_t>(static_cast<unsigned int>(info.hblkhd));
    std::ifstream statm("/proc/self/statm");
    uint64_t pages = 0;
    uint64_t residentPages = 0;
    if (statm >> pages >> residentPages) {
        figures.resident = residentPages * static_cast<uint64_t>(sysconf(_SC_PAGESIZE));
    }
#elif defined(__APPLE__)
    malloc_statistics_t statistics{};
    malloc_zone_statistics(nullptr, &statistics);
    figures.heapAllocated = statistics.size_in_use;
    figures.heapReserved = statistics.size_allocated;
    mach_task_basic_info_data_t info{};
    mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
    if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO, reinterpret_cast<task_info_t>(&info), &count) ==
        KERN_SUCCESS) {
        figures.resident = info.resident_size;
    }
#endif
    return figures;
}

}

void applyMemoryBudget(int64_t megabytes) {
    memoryBudget.store(megabytes > 0 ? megabytes : 0);
}

void releaseMemory() {
#if defined(__GLIBC__)
    malloc_trim(0);
#elif defined(__APPLE__)
    malloc_zone_pressure_relief(nullptr, 0);
#endif
}

std::string memoryReport() {
    const auto figures = measure();
    return json_writer::Object()
        .number("heapAllocMB", static_cast<double>(figures.heapAllocated / kMegabyte))
        .number("heapSysMB", static_cast<double>(figures.heapReserved / kMegabyte))
        .number("sysMB", static_cast<double>(figures.resident / kMegabyte))
        .number("released", 0)
        .number("numGC", 0)
        .number("budgetMB", static_cast<double>(memoryBudget.load()))
        .str();
}

}
