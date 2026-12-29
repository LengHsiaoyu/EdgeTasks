#include <windows.h>
#include <shellapi.h>
#include <algorithm>
#include <climits>
#include <cstdio>
#include <filesystem>
#include <string>

namespace {
bool drawsCheck(HICON icon, int size) {
    BITMAPINFO bi{};
    auto& head=bi.bmiHeader;
    head.biSize=sizeof(head); head.biWidth=size; head.biHeight=-size;
    head.biPlanes=1; head.biBitCount=32;
    HDC dc=CreateCompatibleDC(nullptr);
    void* raw=nullptr;
    HBITMAP bmp=dc ? CreateDIBSection(dc,&bi,DIB_RGB_COLORS,&raw,nullptr,0) : nullptr;
    bool result=false;
    if (bmp && raw) {
        auto previous=SelectObject(dc,bmp);
        auto* pixels=static_cast<DWORD*>(raw);
        constexpr DWORD base=0x00F0A020;
        std::fill_n(pixels,size*size,base);
        const bool drew=DrawIconEx(dc,0,0,icon,size,size,0,nullptr,DI_NORMAL)!=FALSE;
        GdiFlush();
        const auto sample=[&](double x,double y){ return pixels[int(y*size)*size+int(x*size)]&0xFFFFFF; };
        result=drew && sample(0,0)==base && sample(.23,.30)==0 &&
               sample(.43,.65)==0xFFFFFF && sample(.68,.40)==0xFFFFFF;
        if (!result) std::printf("draw %d: %d [%06lx %06lx %06lx %06lx]\n",size,drew,
                                  sample(0,0),sample(.23,.30),sample(.43,.65),sample(.68,.40));
        SelectObject(dc,previous);
    }
    if (bmp) DeleteObject(bmp);
    if (dc) DeleteDC(dc);
    return result;
}

bool hasExpectedIconGroup(HMODULE module) {
    auto res=FindResourceW(module,MAKEINTRESOURCEW(101),RT_GROUP_ICON);
    if (!res) return false;
    const auto size=SizeofResource(module,res);
    auto data=static_cast<const BYTE*>(LockResource(LoadResource(module,res)));
    // GRPICONDIR: 6-byte header, followed by 14 bytes per entry.
    constexpr BYTE dimensions[]{16,24,32,48,64,128,0};
    if (!data || size!=6+14*sizeof(dimensions) || data[4]!=sizeof(dimensions) || data[5]!=0) return false;
    for (size_t i=0;i<sizeof(dimensions);++i) {
        const auto* item=data+6+14*i;
        if (item[0]!=dimensions[i] || item[1]!=dimensions[i] || item[6]!=32) return false;
    }
    return true;
}

bool checkIcon(const std::filesystem::path& file) {
    HICON large{}, small{};
    const auto extracted=ExtractIconExW(file.c_str(),0,&large,&small,1);
    const bool fromShell=extracted>0 && extracted!=UINT_MAX;
    if (!fromShell || !large || !small)
        std::printf("Shell extract returned %u [large=%d small=%d], error %lu\n",
                    extracted,large!=nullptr,small!=nullptr,GetLastError());
    bool matched=fromShell && large && small && drawsCheck(large,32) && drawsCheck(small,16);
    if (large) DestroyIcon(large);
    if (small) DestroyIcon(small);
    auto module=LoadLibraryExW(file.c_str(),nullptr,LOAD_LIBRARY_AS_DATAFILE|LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if (!module) { std::printf("LoadLibraryEx failed, error %lu\n",GetLastError()); return false; }
    if (!hasExpectedIconGroup(module)) { std::printf("Unexpected icon group\n"); matched=false; }
    for (int size : {128,256}) {
        auto icon=static_cast<HICON>(LoadImageW(module,MAKEINTRESOURCEW(101),IMAGE_ICON,size,size,LR_DEFAULTCOLOR));
        if (!icon) std::printf("LoadImage %d failed, error %lu\n",size,GetLastError());
        if (!icon || !drawsCheck(icon,size)) matched=false;
        if (icon) {
            ICONINFO info{};
            BITMAP image{};
            if (!GetIconInfo(icon,&info) || GetObjectW(info.hbmColor,sizeof(image),&image)!=sizeof(image) ||
                image.bmWidth!=size || image.bmHeight!=size) {
                std::printf("Unexpected bitmap size %ldx%ld (expected %d)\n",image.bmWidth,image.bmHeight,size);
                matched=false;
            }
            if (info.hbmColor) DeleteObject(info.hbmColor);
            if (info.hbmMask) DeleteObject(info.hbmMask);
            DestroyIcon(icon);
        }
    }
    FreeLibrary(module);
    return matched;
}
}

int main(int argc,char** argv) {
    if (argc<2) return 2;
    std::wstring name(32768,L'\0');
    const auto length=GetModuleFileNameW(nullptr,name.data(),static_cast<DWORD>(name.size()));
    if (!length || length>=name.size()) return 2;
    name.resize(length);
    const auto dir=std::filesystem::path(name).parent_path();
    bool passed=true;
    for (int i=1;i<argc;++i) {
        const bool ok=checkIcon(dir/argv[i]);
        std::printf("%s: %s\n",argv[i],ok ? "black and white check icon extracted" : "icon verification failed");
        passed&=ok;
    }
    return passed ? 0 : 1;
}
