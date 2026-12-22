#pragma once
// Pure update logic (no hardware): version compare, manifest parsing, signature check.
// Testable on a PC; see checks/ota_core_test.cpp.
#include <cJSON.h>
#include <memory>
#include <mbedtls/base64.h>
#include <mbedtls/md.h>
#include <mbedtls/pk.h>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <string>

struct Manifest { std::string version, file, sig; unsigned long size = 0; };

static bool parseVersion(const char *s, int v[3]) {
    if (!s) return false;
    const char *p = s;
    for (int i = 0; i < 3; ++i) {
        if (!isdigit((unsigned char)*p)) return false;
        long x = 0;
        while (isdigit((unsigned char)*p)) { x = x * 10 + (*p - '0'); if (x > 9999) return false; ++p; }
        v[i] = (int)x;
        if (i < 2) { if (*p != '.') return false; ++p; }
    }
    return *p == 0;
}
// True only when `candidate` is a strictly higher "major.minor.patch" than `current`.
static bool versionNewer(const char *candidate, const char *current) {
    int a[3], b[3];
    if (!parseVersion(candidate, a) || !parseVersion(current, b)) return false;
    for (int i = 0; i < 3; ++i) if (a[i] != b[i]) return a[i] > b[i];
    return false;
}
static bool safeFileName(const char *f) {
    const size_t n = f ? strlen(f) : 0;
    if (n < 5 || n > 64 || strcmp(f + n - 4, ".bin") != 0 || strstr(f, "..")) return false;
    for (size_t i = 0; i < n; ++i)
        if (!isalnum((unsigned char)f[i]) && f[i] != '.' && f[i] != '_' && f[i] != '-') return false;
    return true;
}
static bool parseManifest(const char *json, Manifest &m, std::string &error) {
    std::unique_ptr<cJSON, decltype(&cJSON_Delete)> doc(cJSON_Parse(json), cJSON_Delete);
    if (!doc) { error = "bad manifest"; return false; }
    auto version = cJSON_GetObjectItemCaseSensitive(doc.get(), "version");
    auto file = cJSON_GetObjectItemCaseSensitive(doc.get(), "file");
    auto size = cJSON_GetObjectItemCaseSensitive(doc.get(), "size");
    auto sig = cJSON_GetObjectItemCaseSensitive(doc.get(), "sig");
    int v[3];
    if (!cJSON_IsString(version) || !parseVersion(version->valuestring, v)) { error = "bad version"; return false; }
    if (!cJSON_IsString(file) || !safeFileName(file->valuestring)) { error = "bad file name"; return false; }
    if (!cJSON_IsNumber(size) || size->valuedouble < 65536 || size->valuedouble > 4000000) { error = "bad size"; return false; }
    if (!cJSON_IsString(sig) || !*sig->valuestring || strlen(sig->valuestring) > 200) { error = "bad signature field"; return false; }
    m.version = version->valuestring; m.file = file->valuestring;
    m.size = (unsigned long)size->valuedouble; m.sig = sig->valuestring;
    return true;
}
static std::string hexOf(const unsigned char *b, size_t n) {
    std::string out;
    char h[3];
    for (size_t i = 0; i < n; ++i) { snprintf(h, sizeof h, "%02x", b[i]); out += h; }
    return out;
}
// The publisher signs: "<version>\n<sha256 of firmware, hex>". Binding the version to the image
// stops someone from re-labelling an old signed image as a newer release.
static bool verifyRelease(const char *publicKeyPem, const std::string &version,
                          const unsigned char firmwareHash[32], const std::string &signatureBase64) {
    if (!publicKeyPem || !*publicKeyPem) return false;
    unsigned char sig[128];
    size_t sigLen = 0;
    if (mbedtls_base64_decode(sig, sizeof sig, &sigLen, (const unsigned char *)signatureBase64.data(),
                              signatureBase64.size()) != 0 || sigLen == 0) return false;
    const std::string message = version + "\n" + hexOf(firmwareHash, 32);
    unsigned char digest[32];
    if (mbedtls_md(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), (const unsigned char *)message.data(),
                   message.size(), digest) != 0) return false;
    mbedtls_pk_context pk;
    mbedtls_pk_init(&pk);
    bool ok = mbedtls_pk_parse_public_key(&pk, (const unsigned char *)publicKeyPem, strlen(publicKeyPem) + 1) == 0 &&
              mbedtls_pk_verify(&pk, MBEDTLS_MD_SHA256, digest, sizeof digest, sig, sigLen) == 0;
    mbedtls_pk_free(&pk);
    return ok;
}
