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
    texture_upload_trace::Log trace{file, 2};
    trace.upload(5, "source-map", 0x123, 2, 10, 1, 3, 4, 5, 6, 4, hash, true);
    trace.decision(6, "preload-hash", 0x123, 2, 10, 1, hash, true);
    trace.decision(7, "preload-hash", 0x123, 2, 10, 1, hash, false);
    std::rewind(file);
    char buffer[2048]{};
    const auto length = std::fread(buffer, 1, sizeof(buffer) - 1, file);
    const std::string text(buffer, length);
    std::fclose(file);
    check("upload has frame, source, rectangle and checksum", text.find("frame=5 path=source-map bp=0123 psm=02 bw=10") != std::string::npos &&
        text.find("layer=1 rect=3,4,5,6 bpp=4 hash=") != std::string::npos);
    check("hash decision logged", text.find("frame=6 path=preload-hash") != std::string::npos && text.find("result=hit") != std::string::npos);
    check("limit follows last record and later record omitted", text.find("log limit reached") > text.find("frame=6") &&
        text.find("log limit reached") != std::string::npos && text.find("frame=7") == std::string::npos);
    return failed ? 1 : 0;
}
