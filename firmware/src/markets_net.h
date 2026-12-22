#pragma once
#include "markets_parse.h"

static String encode64(const unsigned char *bytes, size_t length) {
    unsigned char out[320];
    size_t n = 0;
    if (mbedtls_base64_encode(out, sizeof out, &n, bytes, length)) return "";
    out[n] = 0;
    return reinterpret_cast<const char *>(out);
}

static String signature512(const char *secret, const String &message) {
    unsigned char digest[64];
    if (mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA512),
        reinterpret_cast<const unsigned char *>(secret), strlen(secret),
        reinterpret_cast<const unsigned char *>(message.c_str()), message.length(), digest)) return "";
    const char hex[] = "0123456789abcdef";
    char out[129];
    for (unsigned i = 0; i < sizeof digest; ++i) {
        out[2*i] = hex[digest[i] >> 4];
        out[2*i+1] = hex[digest[i] & 15];
    }
    out[128] = 0;
    return out;
}

static String krakenGet(const Creds &c, const String &path, String &body) {
    unsigned char key[128], digest[32], signature[64];
    size_t size = 0;
    if (mbedtls_base64_decode(key, sizeof key, &size, reinterpret_cast<const unsigned char *>(c.secret),
                              strlen(c.secret)) || !size) return "Signing error";
    const String nonce = msText();
    const String message = nonce + path;
    if (mbedtls_md(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256),
                   reinterpret_cast<const unsigned char *>(message.c_str()), message.length(), digest) ||
        mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA512), key, size, digest, sizeof digest, signature))
        return "Signing error";
    String auth = encode64(signature, sizeof signature);
    if (!auth.length()) return "Signing error";
    return call("https://futures.kraken.com/derivatives" + path,
                {{"APIKey", c.key}, {"Nonce", nonce}, {"Authent", auth}}, nullptr, body);
}

static String bingGet(const Creds &c, const String &path, String &body) {
    const String query = "timestamp=" + msText();
    String sig = hmacHex(c.secret, query);
    if (!sig.length()) return "Signing error";
    return call("https://open-api.bingx.com" + path + "?" + query + "&signature=" + sig,
                {{"X-BX-APIKEY", c.key}}, nullptr, body);
}

static String gateGet(const Creds &c, const String &path, const String &query, String &body) {
    // SHA-512 of the empty GET body.
    const char emptyHash[] = "cf83e1357eefb8bdf1542850d66d8007d620e4050b5715dc83f4a921d36ce9ce"
                             "47d0d13c5d85f2b0ff8318d2877eec2f63b931bd47417a81a538327af927da3e";
    const String ts = String((unsigned long)time(nullptr));
    String sig = signature512(c.secret, "GET\n" + path + "\n" + query + "\n" + emptyHash + "\n" + ts);
    if (!sig.length()) return "Signing error";
    String url = "https://api.gateio.ws" + path;
    if (query.length()) url += "?" + query;
    return call(url, {{"KEY", c.key}, {"Timestamp", ts}, {"SIGN", sig}}, nullptr, body);
}

static String whitePost(const Creds &c, const String &path, String &body) {
    const String payload = "{\"request\":\"" + path + "\",\"nonce\":" + msText() + ",\"nonceWindow\":true}";
    String encodedBody = encode64(reinterpret_cast<const unsigned char *>(payload.c_str()), payload.length());
    String sig = signature512(c.secret, encodedBody);
    if (!encodedBody.length() || !sig.length()) return "Signing error";
    return call("https://whitebit.com" + path, {{"Content-Type", "application/json"},
        {"X-TXC-APIKEY", c.key}, {"X-TXC-PAYLOAD", encodedBody}, {"X-TXC-SIGNATURE", sig}},
        payload.c_str(), body);
}

static String fetchMarkets(Ex ex, Frame &frame, const Creds &c) {
    double total = 0;
    String cursor;
    const unsigned gateLimit = 10;
    for (unsigned page = 0; page < 32; ++page) {
        String body, err;
        switch (ex) {
            case Ex::Polymarket: {
                String url = String("https://data-api.polymarket.com/v2/positions?limit=6&user=") + c.key;
                if (cursor.length()) url += "&cursor=" + encoded(cursor);
                err = call(url, {}, nullptr, body);
                break;
            }
            case Ex::Kraken: err = krakenGet(c, "/api/v3/openpositions", body); break;
            case Ex::BingX: err = bingGet(c, "/openApi/swap/v2/user/positions", body); break;
            case Ex::Gate:
                err = gateGet(c, "/api/v4/futures/usdt/positions",
                    String("holding=true&limit=") + gateLimit + "&offset=" + (page * gateLimit), body);
                break;
            case Ex::WhiteBIT: err = whitePost(c, "/api/v4/collateral-account/positions/open", body); break;
            default: return "Unknown exchange";
        }
        if (err.length()) return err;
        unsigned count = 0;
        std::string next;
        auto error = readMarkets(ex, body.c_str(), frame, total, count, next);
        if (!error.empty()) return error.c_str();
        if (ex == Ex::Gate && count == gateLimit) continue;
        if (next.empty()) {
            frame.total = formatMoney(total);
            return "";
        }
        if (cursor == next.c_str()) return "Cursor error";
        cursor = next.c_str();
    }
    return "Page limit";
}
