// Host-side check of the update logic.
//   g++ -std=c++17 -I/usr/include/cjson ota_core_test.cpp -lcjson -lmbedcrypto -lmbedx509 -o ota_core_test
//   ./ota_core_test                              unit checks only
//   ./ota_core_test <update dir> <ota_key.h>     also verify a release made by tools/release.py
#include "../firmware/src/ota_core.h"
#include <cassert>
#include <fstream>
#include <iostream>
#include <regex>
#include <sstream>
static std::string slurp(const std::string &path) {
    std::ifstream f(path, std::ios::binary); assert(f);
    std::stringstream s; s << f.rdbuf(); return s.str();
}
int main(int argc, char **argv) {
    assert(versionNewer("0.7.1", "0.7.0") && versionNewer("1.0.0", "0.9.9") && versionNewer("0.10.0", "0.9.0"));
    assert(!versionNewer("0.7.0", "0.7.0") && !versionNewer("0.6.9", "0.7.0") && !versionNewer("abc", "0.7.0"));
    assert(!versionNewer("0.7", "0.6.0") && !versionNewer("0.7.1.2", "0.7.0") && !versionNewer("", "0.7.0"));
    assert(safeFileName("firmware-0.7.1.bin") && !safeFileName("../x.bin") && !safeFileName("a/b.bin") && !safeFileName("x.exe"));
    Manifest m; std::string err;
    assert(parseManifest(R"({"version":"0.7.1","file":"firmware-0.7.1.bin","size":1000000,"sig":"AAAA"})", m, err) && m.size == 1000000);
    assert(!parseManifest(R"({"version":"0.7.1","file":"../evil.bin","size":1000000,"sig":"AAAA"})", m, err));
    assert(!parseManifest(R"({"version":"0.7.1","file":"f.bin","size":10,"sig":"AAAA"})", m, err));
    assert(!parseManifest(R"({"version":"x","file":"f.bin","size":1000000,"sig":"AAAA"})", m, err));
    assert(!parseManifest("garbage", m, err));
    unsigned char zero[32] = {0};
    assert(!verifyRelease("", "0.7.1", zero, "AAAA"));  // no key: never accept
    if (argc >= 3) {
        const std::string dir = argv[1];
        assert(parseManifest(slurp(dir + "/manifest.json").c_str(), m, err));
        const std::string firmware = slurp(dir + "/" + m.file);
        assert(firmware.size() == m.size);
        std::string pem;  // rebuild the PEM from the C string pieces in ota_key.h
        const std::string header = slurp(argv[2]);
        const std::regex quoted("\"((?:[^\"\\\\]|\\\\.)*)\"");
        for (std::sregex_iterator it(header.begin(), header.end(), quoted), end; it != end; ++it) pem += (*it)[1];
        for (size_t p; (p = pem.find("\\n")) != std::string::npos;) pem.replace(p, 2, "\n");
        unsigned char hash[32];
        mbedtls_md(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), (const unsigned char *)firmware.data(), firmware.size(), hash);
        assert(verifyRelease(pem.c_str(), m.version, hash, m.sig));
        assert(!verifyRelease(pem.c_str(), "9.9.9", hash, m.sig));          // relabelled version
        unsigned char bad[32]; memcpy(bad, hash, 32); bad[0] ^= 1;
        assert(!verifyRelease(pem.c_str(), m.version, bad, m.sig));         // modified firmware
        std::string sig = m.sig; sig[10] = sig[10] == 'A' ? 'B' : 'A';
        assert(!verifyRelease(pem.c_str(), m.version, hash, sig));          // damaged signature
        std::cout << "release " << m.version << " verified\n";
    }
    std::cout << "all update checks passed\n";
}
