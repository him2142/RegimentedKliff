#pragma once
// menuattack2l: menu language. KliffWings.ini [General] Language=<code> (read at game start).
// Strings are looked up by their English text; a missing translation shows the English. Built-in tables
// (i18n_tables.inc, generated from lang/*.txt) can be overridden / extended with KliffWings_lang_<code>.txt next to
// the .asi: one "English text => translation" per line (# = comment). A translation whose %-placeholders differ
// from the English one is rejected (logged) so a bad line can never crash a printf.
#include <string>

namespace i18n
{
    void Init(const std::string& code, const std::string& dir);   // once, at start (before the menu fonts)
    const char* L(const char* en);          // translation, or en itself
    const char* Code();                     // language in use ("en" when none)
    // what the fonts need for the language in use
    bool NeedsCjk();                        // zh-CN / ja / ko: a system CJK font is merged in
    const char* CjkCode();                  // "zh-CN", "ja", "ko" or ""
    const std::string& AllText();           // every translated string (for the glyph ranges)
    void FallBackToEnglish(const char* why);   // the font for the language is missing
    bool PlaceholdersMatch(const char* a, const char* b);
}
inline const char* L(const char* en) { return i18n::L(en); }
