// The password of the web page and its API: HTTP Digest authentication (RFC 7616). Browsers,
// curl and file managers know it, and the password itself is never on its way
#pragma once

#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace igotek {

class WebLogin {
public:
    static constexpr char kUser[] = "igotek";      // if nobody has chosen another name
    static constexpr size_t kShortest = 8, kLongest = 64, kLongestUser = 32;
    enum class Answer { kYes, kNo, kAgain };    // kAgain: right, but with an old number of ours

    // md5 returns 32 small hex digits, and random something new that nobody can guess
    WebLogin(std::function<std::string(const std::string &)> md5, std::function<std::string()> random)
        : md5_(std::move(md5)), random_(std::move(random)) {}

    // Null if they are good. Browsers do not agree on how to send letters with accents
    static const char *problem(const std::string &user, const std::string &password);
    // What to keep: the user, and something instead of the password. It is also secret, but
    // only good for iGotek
    std::string key(const std::string &user, const std::string &password) const;
    // Empty: nobody needs a password
    void set_key(const std::string &key);
    bool needed() const;
    std::string user() const;
    // header: "Authorization" of the request
    Answer check(const std::string &method, const std::string &uri, const std::string &header);
    // For "WWW-Authenticate"
    std::string challenge(Answer why);

private:
    // A number we gave out, and which requests came with it. Each may come only once, or
    // somebody who listens could send it again
    struct Number {
        std::string text;
        uint32_t highest = 0;
        uint64_t seen = 0;             // bit 0 is the highest
        uint32_t used = 0;             // when, 0 for never
    };
    static constexpr size_t kNumbers = 24;

    const std::function<std::string(const std::string &)> md5_;
    const std::function<std::string()> random_;
    mutable std::mutex mutex_;
    std::string user_ = kUser, key_;
    std::vector<Number> numbers_;      // oldest first
    uint32_t clock_ = 0;
};

}  // namespace igotek
