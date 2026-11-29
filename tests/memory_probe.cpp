
#include <windows.h>
#include <psapi.h>
#include <algorithm>
#include <iostream>
#include <string>
#include <vector>

int main(int argc, char** argv) {
    if (argc != 2) return 1;
    const auto pid = static_cast<DWORD>(std::stoul(argv[1]));
    HANDLE process = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, pid);
    if (!process) return 2;
    SYSTEM_INFO system{};
    GetSystemInfo(&system);
    std::vector<ULONG_PTR> buffer(8192);
    bool ready = false;
    while (buffer.size() <= 1u << 22) {
        if (QueryWorkingSet(process, buffer.data(), static_cast<DWORD>(buffer.size() * sizeof(ULONG_PTR)))) {
            ready = true;
            break;
        }
        if (GetLastError() != ERROR_BAD_LENGTH) break;
        buffer.resize(buffer.size() * 2);
    }
    if (!ready || buffer[0] >= buffer.size()) { CloseHandle(process); return 3; }
    std::vector<uintptr_t> pages;
    for (size_t i = 1; i <= buffer[0]; ++i) {
        PSAPI_WORKING_SET_BLOCK block{buffer[i]};
        pages.push_back(static_cast<uintptr_t>(block.VirtualPage) * system.dwPageSize);
    }
    std::ranges::sort(pages);
    uint64_t image = 0, mapped = 0, priv = 0, other = 0;
    MEMORY_BASIC_INFORMATION region{};
    uintptr_t begin = 0, end = 0;
    for (auto address : pages) {
        if (address < begin || address >= end) {
            if (!VirtualQueryEx(process, reinterpret_cast<void*>(address), &region, sizeof region)) {
                other += system.dwPageSize;
                continue;
            }
            begin = reinterpret_cast<uintptr_t>(region.BaseAddress);
            end = begin + region.RegionSize;
        }
        switch (region.Type) {
        case MEM_IMAGE: image += system.dwPageSize; break;
        case MEM_MAPPED: mapped += system.dwPageSize; break;
        case MEM_PRIVATE: priv += system.dwPageSize; break;
        default: other += system.dwPageSize; break;
        }
    }
    CloseHandle(process);
    std::cout << "{\"ImageMiB\":" << image/1048576.0 << ",\"MappedMiB\":" << mapped/1048576.0
              << ",\"PrivateResidentMiB\":" << priv/1048576.0 << ",\"OtherMiB\":" << other/1048576.0 << "}\n";
}
