// Part of ps2-native-recomp, GPL-3.0-or-later.
// ninja ps2pcsx2uploadtracetest; ./ps2pcsx2uploadtracetest
#include "GS/Renderers/HW/TextureUploadTrace.h"

#include <cstdio>
#include <string>

int main()
{
    int failed = 0;
    const auto check = [&](const char* name, bool ok) {
        std::printf("%s %s\n", ok ? "ok " : "BAD", name);
        failed += !ok;
    };

    unsigned char a[] = {1, 2, 0, 0, 3, 4, 0, 0};
    unsigned char b[] = {1, 2, 9, 9, 3, 4, 8, 8};
    const auto hash = texture_upload_trace::checksum(a, 4, 2, 2);
    check("padding does not affect checksum", hash == texture_upload_trace::checksum(b, 4, 2, 2));
    b[4] = 5;
    check("pixel change affects checksum", hash != texture_upload_trace::checksum(b, 4, 2, 2));
    check("empty checksum", texture_upload_trace::checksum(a, 4, 2, 0) == 14695981039346656037ull);
    check("start frame parsed", texture_upload_trace::start_frame("123") == 123);
    check("invalid start frame ignored", texture_upload_trace::start_frame("-1") == 0 &&
        texture_upload_trace::start_frame("999999999999999") == 0 && texture_upload_trace::start_frame("12x") == 0);

    std::FILE* file = std::tmpfile();
    if (!file) return 1;
    texture_upload_trace::Log trace{file, 4};
    trace.upload(5, "source-map", 0x123, 2, 10, 42, 1, 3, 4, 5, 6, 7, 8, 4, hash, true);
    trace.source_lifecycle(5, "source-create", 42, 0x123, 2, 10, 64, 32, 2, 3, 60, 28, "vram");
    trace.source_event(6, "source-invalidate", 42, 0x123, 2, 10, 0, 3, 4, 5, 6, 0x456, 2, 10, 9);
    trace.decision(7, "preload-hash", 0x123, 2, 10, 1, hash, true);
    trace.decision(8, "preload-hash", 0x123, 2, 10, 1, hash, false);
    std::rewind(file);
    char buffer[2048]{};
    const auto length = std::fread(buffer, 1, sizeof(buffer) - 1, file);
    const std::string text(buffer, length);
    std::fclose(file);
    check("upload identifies source and GPU destination", text.find("frame=5 path=source-map sid=42 bp=0123 psm=02 bw=10") != std::string::npos &&
        text.find("layer=1 rect=3,4,5,6 dest=7,8 bpp=4 hash=") != std::string::npos);
    check("source lifecycle records size, region and backing", text.find("path=source-create sid=42 bp=0123") != std::string::npos &&
        text.find("size=64x32 region=2,3,60,28 backing=vram") != std::string::npos);
    check("invalidation records source and write page", text.find("path=source-invalidate sid=42") != std::string::npos &&
        text.find("write=0456/02/10 page=9") != std::string::npos);
    check("hash decision logged", text.find("frame=7 path=preload-hash") != std::string::npos && text.find("result=hit") != std::string::npos);
    check("limit follows last record and later record omitted", text.find("log limit reached") > text.find("frame=7") &&
        text.find("log limit reached") != std::string::npos && text.find("frame=8") == std::string::npos);
    return failed ? 1 : 0;
}
