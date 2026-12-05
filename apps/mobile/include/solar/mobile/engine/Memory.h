#pragma once

#include <cstdint>
#include <string>

namespace solar::mobile {

void applyMemoryBudget(int64_t megabytes);
void releaseMemory();
std::string memoryReport();

}
