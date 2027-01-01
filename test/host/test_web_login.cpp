#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "igotek/web_login.h"

using igotek::WebLogin;
using Answer = WebLogin::Answer;

#define CHECK(x) do { if (!(x)) { std::printf("%s:%d: %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)

// The board has it in its ROM
std::string md5(const std::string &in) {
    static constexpr int kTurns[4][4] = {{7, 12, 17, 22}, {5, 9, 14, 20}, {4, 11, 16, 23}, {6, 10, 15, 21}};
    std::array<uint32_t, 4> s = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476};
    std::string m = in + '\x80';
    while (m.size() % 64 != 56) m += '\0';
    for (int i = 0; i < 8; i++) m += (char)((uint64_t)in.size() * 8 >> 8 * i);
    for (size_t at = 0; at < m.size(); at += 64) {
        auto [a, b, c, d] = s;
        for (int i = 0; i < 64; i++) {
            const int g[] = {i, 5 * i + 1, 3 * i + 5, 7 * i};
            const uint32_t f = i < 16 ? (b & c) | (~b & d) : i < 32 ? (d & b) | (~d & c) : i < 48 ? b ^ c ^ d : c ^ (b | ~d);
            uint32_t word = 0;
            for (int k = 0; k < 4; k++) word |= (uint32_t)(unsigned char)m[at + g[i / 16] % 16 * 4 + k] << 8 * k;
            const uint32_t x = a + f + word + (uint32_t)std::floor(std::fabs(std::sin(i + 1.0)) * 4294967296.0);
            const int t = kTurns[i / 16][i % 4];
            a = d, d = c, c = b, b += x << t | x >> (32 - t);
        }
        s = {s[0] + a, s[1] + b, s[2] + c, s[3] + d};
    }
    std::string out;
    char hex[3];
    for (const uint32_t v : s) for (int k = 0; k < 4; k++) std::snprintf(hex, sizeof(hex), "%02x", (unsigned)(v >> 8 * k & 255)), out += hex;
    return out;
}

int made = 0;
std::string nonce_of(const std::string &challenge) {
    const size_t at = challenge.find("nonce=\"") + 7;
    return challenge.substr(at, challenge.find('"', at) - at);
}
// As a browser does it
std::string header(const std::string &password, const std::string &nonce, int count, const std::string &method, const std::string &uri, const std::string &user = "igotek") {
    char nc[9];
    std::snprintf(nc, sizeof(nc), "%08x", count);
    const std::string response = md5(md5(user + ":iGotek:" + password) + ":" + nonce + ":" + nc + ":abc:auth:" + md5(method + ":" + uri));
    return "Digest username=\"" + user + "\", realm=\"iGotek\", nonce=\"" + nonce + "\", uri=\"" + uri + "\", algorithm=MD5, response=\"" + response +
           "\", qop=auth, nc=" + nc + ", cnonce=\"abc\"";
}

int main() {
    CHECK(md5("") == "d41d8cd98f00b204e9800998ecf8427e");
    CHECK(md5("12345678901234567890123456789012345678901234567890123456789012345678901234567890") == "57edf4a22be3c955ac49da2e2107b67a");

    WebLogin login(md5, [] { return "number" + std::to_string(made++); });
    const std::string state = "/api/v1/state", word = "secret, \"12\"";
    CHECK(!login.needed() && login.check("GET", state, "") == Answer::kYes);
    CHECK(WebLogin::problem("igotek", "1234567") && !WebLogin::problem("igotek", "12345678") && WebLogin::problem("igotek", std::string(65, 'x')) && !WebLogin::problem("igotek", std::string(64, 'x')));
    CHECK(WebLogin::problem("igotek", "p\xc3\xa4ssword") && WebLogin::problem("igotek", "pass\nword"));
    for (const char *bad : {"", "a:b", "a\"b", "a\\b", " a", "a ", "J\xc3\xb6rg"}) CHECK(WebLogin::problem(bad, "12345678"));
    CHECK(!WebLogin::problem("Amiga Fan", "12345678") && !WebLogin::problem(std::string(32, 'x'), "12345678") && WebLogin::problem(std::string(33, 'x'), "12345678"));
    CHECK(login.key("igotek", word).find("secret") == std::string::npos && login.user() == "igotek");
    login.set_key(login.key("igotek", word));
    CHECK(login.needed() && login.user() == "igotek");
    for (const char *bad : {"", "Digest", "Digest ", "Digest x", "Digest nonce=\"", "Digest =,=,", "Basic aWdvdGVrOnNlY3JldA==", "Digest qop=auth, nc=zzzzzzzz", "Digest qop=auth, qop=auth"})
        CHECK(login.check("GET", state, bad) == Answer::kNo);

    const std::string first = login.challenge(Answer::kNo), nonce = nonce_of(first);
    CHECK(first.find("stale") == std::string::npos);
    const auto check = [&](int count, const std::string &n) { return login.check("GET", state, header(word, n, count, "GET", state)); };
    CHECK(check(1, nonce) == Answer::kYes);
    CHECK(check(1, nonce) == Answer::kAgain);                      // somebody has listened
    CHECK(check(0, nonce) == Answer::kAgain);
    CHECK(check(4, nonce) == Answer::kYes && check(2, nonce) == Answer::kYes && check(3, nonce) == Answer::kYes);
    CHECK(check(2, nonce) == Answer::kAgain && check(4, nonce) == Answer::kAgain);
    CHECK(check(67, nonce) == Answer::kYes && check(5, nonce) == Answer::kYes && check(3, nonce) == Answer::kAgain);
    CHECK(check(1000, nonce) == Answer::kYes && check(67, nonce) == Answer::kAgain && check(999, nonce) == Answer::kYes);
    CHECK(check(1001, "another") == Answer::kAgain);               // as after a restart
    CHECK(login.challenge(Answer::kAgain).find("stale=true") != std::string::npos);

    CHECK(login.check("GET", state, header("secret, \"13\"", nonce, 1001, "GET", state)) == Answer::kNo);
    CHECK(login.check("GET", state, header(word, nonce, 1001, "GET", state, "admin")) == Answer::kNo);
    CHECK(login.check("POST", state, header(word, nonce, 1001, "GET", state)) == Answer::kNo);
    CHECK(login.check("GET", "/api/v1/log", header(word, nonce, 1001, "GET", state)) == Answer::kNo);
    CHECK(check(1001, nonce) == Answer::kYes);                     // none of these has used it up

    // Somebody without the password asks all the time. Those who know it do not notice
    for (int i = 0; i < 500; i++) login.challenge(Answer::kNo);
    CHECK(check(1002, nonce) == Answer::kYes);
    // curl takes a new number each time
    for (int i = 0; i < 100; i++) CHECK(check(1, nonce_of(login.challenge(Answer::kNo))) == Answer::kYes);

    const std::string last = nonce_of(login.challenge(Answer::kNo));
    login.set_key(login.key("igotek", "another password"));
    CHECK(check(1, last) == Answer::kNo);

    login.set_key(login.key("Amiga Fan", word));
    CHECK(login.user() == "Amiga Fan");
    const std::string fresh = nonce_of(login.challenge(Answer::kNo));
    CHECK(login.check("GET", state, header(word, fresh, 1, "GET", state, "Amiga Fan")) == Answer::kYes);
    CHECK(login.check("GET", state, header(word, fresh, 2, "GET", state, "amiga fan")) == Answer::kNo);
    CHECK(login.check("GET", state, header(word, fresh, 2, "GET", state)) == Answer::kNo);
    login.set_key("");
    CHECK(!login.needed() && login.user() == "igotek" && login.check("POST", state, "") == Answer::kYes);
}
