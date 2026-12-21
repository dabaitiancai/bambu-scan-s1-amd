#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>
#include <string>
#include <filesystem>
#include <fstream>
#include <shellapi.h>
#pragma comment(lib,"user32.lib")
#pragma comment(lib,"shell32.lib")
namespace fs=std::filesystem;
static int fail(const wchar_t* text,int code,bool headless=false){
    if(!headless) MessageBoxW(nullptr,text,L"Bambu Scan | RX 9060 XT",MB_OK|MB_ICONINFORMATION);
    return code;
}
static bool busy(){
    HANDLE h=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);
    if(h==INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W p{sizeof(p)};
    bool found=false;
    for(BOOL more=Process32FirstW(h,&p);more;more=Process32NextW(h,&p)){
        if(!_wcsicmp(p.szExeFile,L"Bambu Scan.exe")){found=true;break;}
    }
    CloseHandle(h);
    return found;
}
static std::wstring env(const wchar_t* key){
    wchar_t buffer[32768];
    DWORD n=GetEnvironmentVariableW(key,buffer,32768);
    return n && n<32768?std::wstring(buffer,n):std::wstring();
}
int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR args,int){
    int argc=0;
    auto argv=CommandLineToArgvW(GetCommandLineW(),&argc);
    bool check=false,native=false;
    for(int i=1;argv && i<argc;++i){
        if(!wcscmp(argv[i],L"--check")) check=true;
        if(!wcscmp(argv[i],L"--native")) native=true;
    }
    if(argv) LocalFree(argv);
    wchar_t exe[32768];
    if(!GetModuleFileNameW(nullptr,exe,32768)) return 2;
    const fs::path base=fs::path(exe).parent_path();
#ifdef S1_SCREEN_TEST
#ifdef S1_SOFTWARE_VIEW
    const fs::path app=base/L"app-s1-safe";
    // Private, per-process viewer backend. Keep HIP, inference and the S1
    // encoder separate from OpenGL presentation. Do not set global variables.
    if(!fs::exists(app/L"opengl32.dll") || !fs::exists(app/L"libgallium_wgl.dll"))
        return fail(L"兼容显示组件不完整，请检查 app-s1-safe 目录。",15,check);
    SetEnvironmentVariableW(L"GALLIUM_DRIVER",L"llvmpipe");
    SetEnvironmentVariableW(L"LP_NUM_THREADS",L"6");
    SetEnvironmentVariableW(L"QT_OPENGL",L"software");
    SetEnvironmentVariableW(L"QT_OPENGL_DLL",(app/L"opengl32.dll").c_str());
    SetEnvironmentVariableW(L"QSG_RHI_PREFER_SOFTWARE_RENDERER",L"1");
    SetEnvironmentVariableW(L"PATH",(app.wstring()+L";"+env(L"PATH")).c_str());
#else
    const fs::path app=base/L"app-s1";
#endif
    if(!fs::exists(app/L"SKEncoderOriginal.dll") || !fs::exists(app/L"SKEncoder.dll") ||
       !fs::exists(app/L"avcodec-61.dll") || !fs::exists(app/L"s1_avcodec61.dll"))
        return fail(L"S1 回传测试文件不完整。请使用原移植版快捷方式。",14,check);
    SetEnvironmentVariableW(L"BAMBU_S1_SCREEN_STATS",L"1");
#else
    const fs::path app=base/L"app";
#endif
    const fs::path z=base/L"runtime"/L"zluda"/L"zluda.exe";
    const fs::path target=app/(check?L"Bambu Scan Preheat.exe":L"Bambu Scan.exe");
    if(native && !fs::exists(app/L"scan-native.dll"))
        return fail(L"HIP 测试库缺失，请使用普通移植版快捷方式。",13,check);
    SetEnvironmentVariableW(L"BAMBU_NATIVE_OPS",native?L"1":L"0");
    if(!check && busy()) return fail(L"请先保存工作并退出已打开的 Bambu Scan，然后再启动 RX 9060 XT 版。",10);
    if(!fs::exists(z) || !fs::exists(target) || !fs::exists(app/L"bambu_cudart.dll") ||
       !fs::exists(app/L"cudart64_12.dll"))
        return fail(L"适配目录不完整。请保留 app、runtime 和启动器的相对路径。",11,check);
    fs::path sdk=fs::path(env(L"LOCALAPPDATA"))/L"AMD"/L"ROCm"/L"7.2";
    const auto custom=fs::path(env(L"HIP_PATH"));
    if(!custom.empty() && fs::exists(custom/L"bin"/L"rocblas.dll")) sdk=custom;
    if(!fs::exists(sdk/L"bin"/L"rocblas.dll")) sdk=L"C:\\Program Files\\AMD\\ROCm\\7.2";
    if(fs::exists(sdk/L"bin"/L"rocblas.dll")){
        SetEnvironmentVariableW(L"HIP_PATH",sdk.c_str());
        SetEnvironmentVariableW(L"PATH",((sdk/L"bin").wstring()+L";"+env(L"PATH")).c_str());
    }
    // Keep the installed SDK for math libraries. Use the tested driver
    // runtime for queue creation. Restrict this to the launched process.
    const auto driver=base/L"runtime"/L"hip-driver";
    if(env(L"BAMBU_HIP_SDK_ONLY")!=L"1" && fs::exists(driver/L"bin"/L"amdhip64_7.dll") &&
        fs::exists(driver/L"bin"/L"amd_comgr_3.dll")){
        SetEnvironmentVariableW(L"HIP_PATH",driver.c_str());
        SetEnvironmentVariableW(L"PATH",((driver/L"bin").wstring()+L";"+env(L"PATH")).c_str());
    }
    const fs::path plugins=app/L"plugins";
    if(!check && fs::exists(plugins/L"generic"/L"scanamd.dll")){
        auto paths=env(L"QT_PLUGIN_PATH"), keys=env(L"QT_QPA_GENERIC_PLUGINS");
        paths=plugins.wstring()+(paths.empty()?L"":L";"+paths);
        keys=keys.empty()?L"scanamd":keys+L",scanamd";
#ifdef S1_SCREEN_TEST
        if(fs::exists(plugins/L"generic"/L"scanrgb.dll") && env(L"BAMBU_S1_NO_RGB")!=L"1")
            keys+=L",scanrgb";
#endif
        SetEnvironmentVariableW(L"QT_PLUGIN_PATH",paths.c_str());
        SetEnvironmentVariableW(L"QT_QPA_GENERIC_PLUGINS",keys.c_str());
    }
#if defined(S1_SOFTWARE_VIEW)
    SetEnvironmentVariableW(L"BAMBU_AMD_LOG",(base/(check?L"preheat-s1-safe.log":L"graphics-s1-safe.log")).c_str());
#elif defined(S1_SCREEN_TEST)
    SetEnvironmentVariableW(L"BAMBU_AMD_LOG",(base/(check?L"preheat-s1.log":L"graphics-s1.log")).c_str());
#else
    SetEnvironmentVariableW(L"BAMBU_AMD_LOG",(base/(check?L"preheat.log":native?L"graphics-hip.log":L"graphics.log")).c_str());
#endif
    std::wstring cmd=L"\""+z.wstring()+L"\" -- \""+target.wstring()+L"\"";
    PROCESS_INFORMATION p{};
    STARTUPINFOW si{sizeof(si)};
    if(!CreateProcessW(z.c_str(),cmd.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,app.c_str(),&si,&p))
        return fail(L"启动 ZLUDA 失败。请检查适配目录中的 runtime 文件夹。",12,check);
    CloseHandle(p.hThread);
    DWORD status=0;
    if(check) {
        WaitForSingleObject(p.hProcess,INFINITE);
        GetExitCodeProcess(p.hProcess,&status);
    } else if(WaitForSingleObject(p.hProcess,3500)==WAIT_OBJECT_0) {
        GetExitCodeProcess(p.hProcess,&status);
        if(status) fail(L"启动未完成，请查看适配目录下的 graphics.log。",status);
    }
    CloseHandle(p.hProcess);
    return int(status);
}
