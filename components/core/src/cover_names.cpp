#include "igotek/cover_names.h"

#include <algorithm>

#include "igotek/library.h"

namespace igotek {
namespace {

bool digit(char c) { return c >= '0' && c <= '9'; }
bool upper(char c) { return c >= 'A' && c <= 'Z'; }
char lower(char c) { return upper(c) ? (char)(c + 32) : c; }
bool letter(char c) { return lower(c) >= 'a' && lower(c) <= 'z'; }

// "é" is "e", as names come in all spellings. Two bytes of UTF-8, from U+00C0
char plain_letter(char first, char second) {
    static constexpr char kPlain[] = "aaaaaaaceeeeiiiidnooooo ouuuuy saaaaaaaceeeeiiiidnooooo ouuuuy y";
    const int at = ((unsigned char)first - 0xc3) * 64 + (unsigned char)second - 0x80;
    return at >= 0 && at < 64 ? kPlain[at] : ' ';
}

// What counts of a title: small letters and digits. "The Settlers II" and
// "Settlers_2, The" are both "settlers2".
std::string key(std::string_view title) {
    static constexpr std::string_view kRoman[] = {"ii", "iii", "iv", "v", "vi", "vii", "viii", "ix"};
    std::string out, all, word;
    const auto end_word = [&] {
        all += word;
        if (!out.empty())
            for (size_t i = 0; i < std::size(kRoman); i++)
                if (word == kRoman[i]) {
                    word = (char)('2' + i);
                    break;
                }
        if (word != "the" && word != "a" && word != "an" && word != "and") out += word;
        word.clear();
    };
    for (size_t i = 0; i < title.size(); i++) {
        char c = title[i];
        if (c == '\'') continue;       // "Tim's" is "Tims"
        const bool accent = ((unsigned char)c & 0xe0) == 0xc0 && i + 1 < title.size();
        if (accent) c = plain_letter(c, title[++i]);
        if (!letter(c) && !digit(c)) {
            end_word();
            continue;
        }
        // Words may be glued: "ShadowOfTheBeast2", "TauCetiII"
        const char before = i ? title[i - 1] : ' ';
        if (!accent && ((upper(c) && !upper(before)) || digit(c) != digit(before))) end_word();
        word += lower(c);
    }
    end_word();
    return out.empty() ? all : out;
}

// Without "(Europe)", "[cr]", "v1.2" and "AGA"
std::string_view without_details(std::string_view s) {
    if (const auto at = s.find_first_of("([", 1); at != std::string_view::npos) s = s.substr(0, at);
    for (size_t i = 1; i + 1 < s.size(); i++)
        if ((s[i - 1] == ' ' || s[i - 1] == '_' || s[i - 1] == '-') && lower(s[i]) == 'v' && digit(s[i + 1])) s = s.substr(0, i - 1);
    const auto trim = [&] { while (!s.empty() && std::string_view(" _-.,").find(s.back()) != std::string_view::npos) s.remove_suffix(1); };
    trim();
    for (const std::string_view chips : {"AGA", "ECS", "OCS"})
        if (s.size() > 4 && s.ends_with(chips) && !letter(s[s.size() - 4])) s.remove_suffix(3);
    trim();
    return s;
}

// "Turrican II - The Final Fight" is mostly called "Turrican II"
std::string_view main_title(std::string_view title) { return title.substr(0, title.find(" - ")); }

// Of several boxes of a game
int preference(std::string_view box) {
    for (const auto special : {"Compilation", "Coverdisk", "Budget", "Demo", "Promo", "AGA)", "CDTV", "CD32"})
        if (box.find(special, box.find('(')) != std::string_view::npos) return 0;
    return box.find("(Europe") != std::string_view::npos ? 3 : box.find('(') != std::string_view::npos ? 1 : 2;
}

}  // namespace

std::string find_cover(std::string_view boxes, const std::string &disk) {
    const std::string name = parse_disk_name(disk).title;
    const std::string_view title = without_details(name);
    const std::string wanted = key(title), wanted_main = key(main_title(title));
    if (wanted.size() < 2) return "";
    struct Choice {
        std::string_view box;
        int preference = -1;
        void offer(std::string_view other) {
            if (const int p = igotek::preference(other); p > preference) box = other, preference = p;
        }
    } same, longer, shorter;
    std::string longer_title;
    bool unclear = false;
    while (!boxes.empty()) {
        const std::string_view box = boxes.substr(0, boxes.find('\n'));
        boxes.remove_prefix(std::min(boxes.size(), box.size() + 1));
        std::string_view box_title = without_details(box);
        // Hardly anybody writes this
        if (constexpr std::string_view kSeries = "Advanced Dungeons _ Dragons - "; box_title.starts_with(kSeries))
            box_title.remove_prefix(kSeries.size());
        const std::string full = key(box_title);
        if (full == wanted) {
            same.offer(box);
        } else if (full == wanted_main) {
            shorter.offer(box);
        } else if (main_title(box_title).size() < box_title.size() && key(main_title(box_title)) == wanted) {
            // "X" could mean any of "X - One" and "X - Two", but not "X - One Editor"
            if (longer_title.empty() || (longer_title != full && longer_title.starts_with(full))) longer = {}, longer_title = full;
            if (longer_title == full) longer.offer(box);
            else if (!full.starts_with(longer_title)) unclear = true;
        }
    }
    if (same.box.empty() && !unclear) same = longer;
    if (same.box.empty()) same = shorter;
    return std::string(same.box);
}

}  // namespace igotek
