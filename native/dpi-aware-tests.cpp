// Exercise production DLL startup in a mapped game, including the actual
// entry-point hook. No game loop, Steam calls or player files are involved.
#include "patch.hpp"
#include <fstream>
#include <string>
#include <sstream>
static uint8_t* gMapped=nullptr;
static std::wstring gExePath,gDllPath;
static std::wstring gMode;
static int gQueries=0,gRequests=0,gCookieCalls=0;
static uint32_t gRegisters[6]={},gFlags=0,gExpectedFlags=0;
static void* gEntry=nullptr;
static BOOL WINAPI QueryAwareness() {
  ++gQueries;
  return gMode==L"real"?IsProcessDPIAware():gMode==L"existing";
}
static BOOL WINAPI SetAwareness() {
  ++gRequests;
  return gMode==L"real"?SetProcessDPIAware():gMode!=L"failure";
}
static DWORD WINAPI ModulePath(HMODULE module,wchar_t* output,DWORD size) {
  const auto& path=module?gDllPath:gExePath;
  if(path.size()>=size)return size;
  std::memcpy(output,path.c_str(),(path.size()+1)*sizeof(wchar_t));return static_cast<DWORD>(path.size());
}
static HMODULE WINAPI ModuleByName(const wchar_t* name) {return name?nullptr:reinterpret_cast<HMODULE>(gMapped);}
#define IsProcessDPIAware QueryAwareness
#define SetProcessDPIAware SetAwareness
#define GetModuleFileNameW ModulePath
#define GetModuleHandleW ModuleByName
#include "mod.cpp"
#undef IsProcessDPIAware
#undef SetProcessDPIAware
#undef GetModuleFileNameW
#undef GetModuleHandleW
static void Require(bool ok,const char* message) {if(!ok)throw std::runtime_error(message);}
static __declspec(naked) void Cookie() {
  __asm {
    mov dword ptr [gRegisters],eax
    mov dword ptr [gRegisters+4],ecx
    mov dword ptr [gRegisters+8],edx
    mov dword ptr [gRegisters+12],ebx
    mov dword ptr [gRegisters+16],esi
    mov dword ptr [gRegisters+20],edi
    pushfd
    pop dword ptr [gFlags]
    inc gCookieCalls
    ret
  }
}
static __declspec(naked) void ExecuteEntry() {
  __asm {
    push ebx
    push esi
    push edi
    mov eax,11h
    mov ecx,22h
    mov edx,33h
    mov ebx,44h
    mov esi,55h
    mov edi,66h
    stc
    pushfd
    pop dword ptr [gExpectedFlags]
    call dword ptr [gEntry]
    pop edi
    pop esi
    pop ebx
    ret
  }
}
int wmain(int argc,wchar_t** argv) {
  if(argc!=5){std::fprintf(stderr,"Usage: dpi-aware-tests.exe game.exe new-fixture-directory missing|0|1|invalid success|existing|failure|real\n");return 2;}
  try {
    Require(AexConfig{}.dpiAware,"DPIAware must default on");
    for(const char* value:{"0","2","true","01","1junk","","1 = 1"}) {
      std::istringstream text(std::string("DPIAware = ")+value);
      Require(!ReadAexConfig(text).dpiAware,"DPIAware accepted a non-1 value");
    }
    for(const char* value:{"","# DPIAware=0\ndpiaware=0","\xef\xbb\xbf DPIAware = 1 # sharp\n","DPIAware=0\nDPIAware=1"}) {
      std::istringstream text(value);Require(ReadAexConfig(text).dpiAware,"DPIAware default/comments/duplicates incorrect");
    }
    std::istringstream disabled("DPIAware=1\nDPIAware=0");Require(!ReadAexConfig(disabled).dpiAware,"Last DPIAware value did not win");
    std::istringstream bad("DPIAware=0");bad.setstate(std::ios::badbit);Require(ReadAexConfig(bad).dpiAware,"Read error lost default");
    wchar_t path[MAX_PATH];Require(GetFullPathNameW(argv[1],MAX_PATH,path,nullptr)!=0,"Cannot resolve game");gExePath=path;
    Require(GetFullPathNameW(argv[2],MAX_PATH,path,nullptr)!=0,"Cannot resolve fixture");const std::wstring directory=path;
    Require(CreateDirectoryW(directory.c_str(),nullptr)!=0,"Use a new fixture directory");gDllPath=directory+L"\\version.dll";
    const std::wstring setting=argv[3];gMode=argv[4];
    if(setting!=L"missing") {
      std::ofstream config(directory+L"\\aex.cfg");config<<"Log=1\nDPIAware="<<(setting==L"1"?"1":setting==L"0"?"0":"invalid");
      Require(config.good(),"Cannot write config");
    }
    Require(VerifiedGame(gExePath.c_str()),"Unsupported game");
    gMapped=reinterpret_cast<uint8_t*>(LoadLibraryExW(gExePath.c_str(),nullptr,DONT_RESOLVE_DLL_REFERENCES));Require(gMapped!=nullptr,"Cannot map game");
    dpi_aware::Verify(gMapped);
    const uint8_t wrong=0xcc,first=gMapped[dpi_aware::kEntry];WriteMemory(gMapped+dpi_aware::kEntry,&wrong,1);
    bool rejected=false;try{dpi_aware::Install(gMapped,nullptr);}catch(const std::runtime_error&){rejected=true;}
    Require(rejected&&gMapped[dpi_aware::kEntry+1]==0x7d,"Invalid startup accepted or partially patched");
    WriteMemory(gMapped+dpi_aware::kEntry,&first,1);
    Require(DllMain(GetModuleHandleW(nullptr),DLL_PROCESS_ATTACH,nullptr)!=FALSE,"Production DLL initialization failed");
    Require(gQueries==0&&gRequests==0,"DPI API called under loader lock");
    const bool enabled=setting==L"missing"||setting==L"1";
    const auto target=gMapped+dpi_aware::kEntry+5+*reinterpret_cast<int32_t*>(gMapped+dpi_aware::kEntry+1);
    Require(target==(enabled?reinterpret_cast<uint8_t*>(&dpi_aware::Startup):gMapped+dpi_aware::kSecurityCookie),"Production DPIAware config gating failed");
    // Stop after the original cookie call: test the real entry-point bytes
    // without running the uninitialized EXE CRT or opening any UI.
    JumpTo(gMapped,dpi_aware::kSecurityCookie,reinterpret_cast<void*>(&Cookie));
    const uint8_t done=0xc3;WriteMemory(gMapped+dpi_aware::kEntry+5,&done,1);
    const bool initiallyAware=IsProcessDPIAware()!=FALSE;
    gEntry=gMapped+dpi_aware::kEntry;ExecuteEntry();
    Require(gCookieCalls==1,"Original startup call was lost or duplicated");
    for(size_t i=0;i<6;i++)Require(gRegisters[i]==0x11*(i+1),"Startup hook corrupted registers");
    Require(gFlags==gExpectedFlags,"Startup hook corrupted flags");
    const bool existing=gMode==L"existing"||(gMode==L"real"&&initiallyAware);
    Require(gQueries==(enabled?1:0)&&gRequests==(enabled&&!existing?1:0),"DPI request was not gated or existing awareness changed");
    if(gMode==L"real")Require(IsProcessDPIAware()!=FALSE,"Real Windows DPI API did not enable awareness");
    std::ifstream configFile(directory+L"\\aex.cfg");Require(ReadAexConfig(configFile).dpiAware==enabled,"Migrated DPIAware config incorrect");
    if(setting!=L"missing") {
      std::ifstream logFile(directory+L"\\aex.log");const std::string messages{std::istreambuf_iterator<char>(logFile),std::istreambuf_iterator<char>()};
      const char* expected=existing?"already DPI aware":gMode==L"failure"?"could not enable":"system DPI awareness set";
      Require(enabled?messages.find(expected)!=std::string::npos:messages.find("DPIAware")==std::string::npos,"DPI startup log incorrect");
    }
    std::printf("PASS: DPIAware %ls (%ls); production config/migration, guarded entry hook, no loader-lock DPI calls, original startup/registers/flags preserved\n",argv[3],gMode.c_str());
    return 0;
  }catch(const std::exception& error){std::fprintf(stderr,"FAIL: %s\n",error.what());return 1;}
}
