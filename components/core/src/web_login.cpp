#include "igotek/web_login.h"

#include <algorithm>
#include <cctype>
#include <map>

namespace igotek {
namespace {

constexpr char kRealm[] = "iGotek";

// Digest name="value", other=value
std::map<std::string, std::string> fields(const std::string &header) {
    std::map<std::string, std::string> out;
    constexpr char kDigest[] = "digest ";
    constexpr size_t kLength = sizeof(kDigest) - 1;
    if (header.size() < kLength || !std::equal(kDigest, kDigest + kLength, header.begin(), [](char a, char b) { return a == std::tolower((unsigned char)b); })) return out;
    size_t at = kLength;
    while (at < header.size()) {
        while (at < header.size() && (header[at] == ' ' || header[at] == ',')) at++;
        const size_t equals = header.find('=', at);
        if (equals == std::string::npos) break;
        std::string name = header.substr(at, equals - at), value;
        std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return (char)std::tolower(c); });
        at = equals + 1;
        if (at < header.size() && header[at] == '"') {
            for (at++; at < header.size() && header[at] != '"'; at++) {
                if (header[at] == '\\' && at + 1 < header.size()) at++;
                value += header[at];
            }
            if (at == header.size()) return {};
            at++;
        } else {
            while (at < header.size() && header[at] != ',' && header[at] != ' ') value += header[at++];
        }
        if (!out.emplace(std::move(name), std::move(value)).second) return {};
    }
    return out;
}

// Takes as long for a wrong one, wherever it is wrong
bool same(const std::string &a, const std::string &b) {
    if (a.size() != b.size()) return false;
    unsigned char different = 0;
    for (size_t i = 0; i < a.size(); i++) different |= (unsigned char)(a[i] ^ b[i]);
    return !different;
}

}  // namespace

const char *WebLogin::problem(const std::string &user, const std::string &password) {
    const auto other = [](char c) { return c < ' ' || c > '~'; };
    if (user.empty() || user.size() > kLongestUser) return "The user name needs 1 to 32 characters";
    if (std::any_of(user.begin(), user.end(), other) || user.find_first_of(":\"\\") != std::string::npos || user.front() == ' ' || user.back() == ' ')
        return "The user name can have letters from A to Z, digits and most signs, but no accents, quotes or colons";
    if (password.size() < kShortest) return "The password needs at least 8 characters";
    if (password.size() > kLongest) return "The password can have 64 characters at most";
    if (std::any_of(password.begin(), password.end(), other)) return "The password can have letters from A to Z, digits and signs, but no accents";
    return nullptr;
}

std::string WebLogin::key(const std::string &user, const std::string &password) const {
    return user + ":" + md5_(user + ":" + kRealm + ":" + password);
}

void WebLogin::set_key(const std::string &key) {
    std::lock_guard lock(mutex_);
    const size_t colon = key.rfind(':');
    user_ = colon == std::string::npos ? kUser : key.substr(0, colon);
    key_ = key.substr(colon + 1);      // all of it without a colon
    numbers_.clear();
}

bool WebLogin::needed() const {
    std::lock_guard lock(mutex_);
    return !key_.empty();
}

std::string WebLogin::user() const {
    std::lock_guard lock(mutex_);
    return user_;
}

WebLogin::Answer WebLogin::check(const std::string &method, const std::string &uri, const std::string &header) {
    std::lock_guard lock(mutex_);
    if (key_.empty()) return Answer::kYes;
    auto f = fields(header);
    const std::string &count = f["nc"];
    if (f["username"] != user_ || f["qop"] != "auth" || f["uri"] != uri || count.size() != 8 ||
        !std::all_of(count.begin(), count.end(), [](unsigned char c) { return std::isxdigit(c); })) return Answer::kNo;
    const std::string right = md5_(key_ + ":" + f["nonce"] + ":" + count + ":" + f["cnonce"] + ":auth:" + md5_(method + ":" + uri));
    if (!same(right, f["response"])) return Answer::kNo;

    const auto number = std::find_if(numbers_.begin(), numbers_.end(), [&](const Number &n) { return n.text == f["nonce"]; });
    const uint32_t n = (uint32_t)std::stoul(count, nullptr, 16);
    if (number == numbers_.end() || !n) return Answer::kAgain;
    // Browsers send several at once, and they overtake each other
    if (n > number->highest) {
        const uint32_t by = n - number->highest;
        number->seen = by < 64 ? number->seen << by : 0;
        number->highest = n;
    }
    const uint32_t ago = number->highest - n;
    if (ago >= 64 || number->seen >> ago & 1) return Answer::kAgain;
    number->seen |= (uint64_t)1 << ago;
    number->used = ++clock_;
    return Answer::kYes;
}

std::string WebLogin::challenge(Answer why) {
    std::lock_guard lock(mutex_);
    if (numbers_.size() >= kNumbers) {
        // One that was never used, the oldest of them. So asking often does not log others out
        numbers_.erase(std::min_element(numbers_.begin(), numbers_.end(), [](const Number &a, const Number &b) { return a.used < b.used; }));
    }
    numbers_.push_back({random_()});
    return std::string("Digest realm=\"") + kRealm + "\", qop=\"auth\", algorithm=MD5, nonce=\"" + numbers_.back().text + "\"" +
           (why == Answer::kAgain ? ", stale=true" : "");
}

}  // namespace igotek
