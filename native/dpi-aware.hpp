#pragma once
#include "patch.hpp"
#pragma comment(lib,"user32.lib")

namespace dpi_aware {
inline constexpr uint32_t kEntry=0xd8169,kSecurityCookie=0xd87eb;
inline void* original=nullptr;
inline void (*log)(const char*) noexcept=nullptr;

inline void __cdecl Enable() noexcept {
  // Existing compatibility settings or a higher awareness level take precedence.
  if(IsProcessDPIAware()) {
    if(log)log("DPIAware enabled: process is already DPI aware.");
  }else if(SetProcessDPIAware()) {
    if(log)log("DPIAware enabled: system DPI awareness set before game startup.");
  }else {
    if(log)log("DPIAware: Windows could not enable system DPI awareness; continuing with existing settings.");
  }
}

// Replace only the entry point's first CALL. Run outside the loader lock,
// before the game's CRT/UI initialization, then tail-call its original cookie
// initializer with the original registers, flags and return address intact.
inline __declspec(naked) void Startup() {
  __asm {
    pushfd
    pushad
    call Enable
    popad
    popfd
    jmp dword ptr [original]
  }
}

inline void Verify(uint8_t* base) {
  const uint8_t expected[]={0xe8,0x7d,0x06,0,0,0xe9,0x69,0xfe,0xff,0xff};
  const auto* dos=reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
  const auto* nt=reinterpret_cast<const IMAGE_NT_HEADERS*>(base+dos->e_lfanew);
  if(nt->OptionalHeader.AddressOfEntryPoint!=kEntry||std::memcmp(base+kEntry,expected,sizeof(expected)))
    throw std::runtime_error("Unexpected DPI-awareness startup entry point");
}

inline void Install(uint8_t* base,void (*logger)(const char*) noexcept) {
  Verify(base);original=base+kSecurityCookie;log=logger;
  const auto relative=static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&Startup)-reinterpret_cast<uintptr_t>(base+kEntry+5));
  WriteMemory(base+kEntry+1,&relative,4);
}
}
