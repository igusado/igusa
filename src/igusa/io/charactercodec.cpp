// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include "io/charactercodec.h"

#include "common/utf8.h"
#include "io/charsetconverter.h"

#include <QByteArrayView>
#include <QString>
#include <QStringConverter>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>

namespace igusado::igusa {

namespace {

// UTF-8 にした1文字
struct Character
{
    std::uint8_t size = 0; // 0 は不正
    std::array<char, 4> bytes{};
};

Character encodeUtf8(char32_t c)
{
    const auto byte = [](char32_t value) { return static_cast<char>(value); };
    if (c < 0x80)
        return {1, {byte(c)}};
    if (c < 0x800)
        return {2, {byte(0xC0 | c >> 6), byte(0x80 | (c & 0x3F))}};
    if (c < 0x10000)
        return {3, {byte(0xE0 | c >> 12), byte(0x80 | (c >> 6 & 0x3F)), byte(0x80 | (c & 0x3F))}};
    return {4,
            {byte(0xF0 | c >> 18), byte(0x80 | (c >> 12 & 0x3F)), byte(0x80 | (c >> 6 & 0x3F)),
             byte(0x80 | (c & 0x3F))}};
}

// UTF-8 の1文字を、表の引き数にする
std::uint32_t packed(std::string_view character)
{
    std::uint32_t value = 0;
    for (const char c : character)
        value = value << 8 | static_cast<unsigned char>(c);
    return value;
}

std::string_view view(const Character &c)
{
    return {c.bytes.data(), c.size};
}

// text の先頭の1文字
std::string_view firstCharacter(std::string_view text)
{
    std::size_t length = 1;
    while (length < text.size() && utf8::isContinuation(text[length]))
        ++length;
    return text.substr(0, length);
}

// Derived::next(p, end, character) が、1文字を変換してバイト数を返す (不正なら 0)
template <typename Derived> class CodecBase : public ICharacterCodec
{
public:
    explicit CodecBase(std::string name) : m_name(std::move(name)) {}

    const std::string &name() const override { return m_name; }

    std::size_t decode(std::string_view bytes, std::size_t maxSize, std::string &text,
                       int &) const override
    {
        // どの文字コードでも、1バイトが UTF-8 で3バイトを超えることはない。
        // 4バイトずつ書き込むので、その分の余裕を足す
        const std::size_t limit = std::min(maxSize, bytes.size() * 3);
        text.resize(limit + 4);
        char *out = text.data();
        const char *const begin = out;
        const auto *p = reinterpret_cast<const unsigned char *>(bytes.data());
        const unsigned char *const start = p;
        const unsigned char *const end = p + bytes.size();
        std::size_t used = 0;
        while (p < end) {
            Character c;
            const std::size_t length = static_cast<const Derived *>(this)->next(p, end, c);
            if (length == 0 || used + c.size > limit)
                break;
            std::memcpy(out, c.bytes.data(), c.bytes.size());
            out += c.size;
            used += c.size;
            p += length;
        }
        text.resize(static_cast<std::size_t>(out - begin));
        return static_cast<std::size_t>(p - start);
    }

private:
    std::string m_name;
};

template <int UnitSize, bool BigEndian>
class UnicodeCodec final : public CodecBase<UnicodeCodec<UnitSize, BigEndian>>
{
public:
    using CodecBase<UnicodeCodec>::CodecBase;

    std::size_t next(const unsigned char *p, const unsigned char *end, Character &out) const
    {
        if (end - p < UnitSize)
            return 0;
        char32_t c = unit(p);
        std::size_t length = UnitSize;
        if constexpr (UnitSize == 2) {
            if (c >= 0xD800 && c < 0xDC00) {
                const char32_t low = end - p >= 4 ? unit(p + 2) : 0;
                if (low < 0xDC00 || low > 0xDFFF)
                    return 0;
                c = 0x10000 + ((c - 0xD800) << 10) + (low - 0xDC00);
                length = 4;
            }
        }
        if (c > 0x10FFFF || (c >= 0xD800 && c < 0xE000))
            return 0;
        out = encodeUtf8(c);
        return length;
    }

private:
    static char32_t unit(const unsigned char *p)
    {
        char32_t value = 0;
        for (int i = 0; i < UnitSize; ++i)
            value |= static_cast<char32_t>(p[i]) << 8 * (BigEndian ? UnitSize - 1 - i : i);
        return value;
    }
};

// bytes がちょうど1文字になるときだけ、その文字を返す。ascii は、1バイトの ASCII の文字かどうか
Character convertOne(CharsetDecoder &decoder, const std::string &bytes, bool ascii)
{
    decoder.resetState();
    const QString text
        = decoder.decode(QByteArrayView(bytes.data(), static_cast<qsizetype>(bytes.size())));
    // hasError() は、一度エラーになると true のままなので使えない
    if (text.isEmpty() || text.contains(QChar::ReplacementCharacter) || !text.isValidUtf16())
        return {};
    // 不正なバイトは U+001A に置き換えられることもある
    if (text.contains(QChar(0x1A)) && !ascii)
        return {};
    const bool pair = text.size() == 2 && text[0].isHighSurrogate();
    if (text.size() != 1 && !pair)
        return {};
    return encodeUtf8(pair ? QChar::surrogateToUcs4(text[0], text[1]) : text[0].unicode());
}

// 変換表による変換。表は CharsetDecoder の結果から作る
class TableCodec final : public CodecBase<TableCodec>
{
public:
    TableCodec(std::string name, CharsetDecoder &decoder)
        : CodecBase(std::move(name))
        , m_pairs(0x10000)
    {
        const bool isEuc = QString::fromStdString(this->name())
                               .startsWith(QLatin1String("EUC-"), Qt::CaseInsensitive);
        for (unsigned a = 0; a < 0x100; ++a) {
            // EUC の 8E と 8F は、後ろの文字の種類を表す。単独の制御文字とみなす変換器があっても、
            // 後ろの文字を読み間違えないように、1バイトの文字としては認めない
            if (!isEuc || (a != 0x8E && a != 0x8F))
                m_single[a] = convert(decoder, {a});
            if (m_single[a].size)
                continue;
            for (unsigned b = 0; b < 0x100; ++b)
                m_pairs[a << 8 | b] = convert(decoder, {a, b});
        }
        // EUC-JP の補助漢字
        const auto encoding = QString::fromStdString(this->name());
        if (encoding.compare(QLatin1String("EUC-JP"), Qt::CaseInsensitive) == 0) {
            m_triples.resize(0x10000);
            for (unsigned a = 0xA1; a < 0xFF; ++a) {
                for (unsigned b = 0xA1; b < 0xFF; ++b)
                    m_triples[a << 8 | b] = convert(decoder, {tripleLead, a, b});
            }
        }
        if (decoder.usesSystem())
            createCodes();
    }

    bool canEncode() const override { return !m_codes.empty(); }
    bool encode(std::string_view text, std::string &bytes) const override
    {
        bytes.clear();
        while (!text.empty()) {
            const std::string_view character = firstCharacter(text);
            const std::string code = codeOf(character);
            if (code.empty())
                return false;
            bytes += code;
            text.remove_prefix(character.size());
        }
        return true;
    }
    // UTF-8 の1文字を表すバイト列。なければ空
    std::string codeOf(std::string_view character) const
    {
        const auto found = m_codes.find(packed(character));
        return found == m_codes.end() ? std::string() : found->second;
    }

    std::size_t next(const unsigned char *p, const unsigned char *end, Character &out) const
    {
        out = m_single[p[0]];
        if (out.size)
            return 1;
        if (end - p < 2)
            return 0;
        out = m_pairs[static_cast<std::size_t>(p[0]) << 8 | p[1]];
        if (out.size)
            return 2;
        if (m_triples.empty() || p[0] != tripleLead || end - p < 3)
            return 0;
        out = m_triples[static_cast<std::size_t>(p[1]) << 8 | p[2]];
        return out.size ? 3 : 0;
    }

private:
    static constexpr unsigned tripleLead = 0x8F;

    // 逆向きの表を作る
    void createCodes()
    {
        CharsetEncoder encoder(name(), CharsetUse::Table);
        const auto add = [&](const Character &character, std::initializer_list<unsigned> values) {
            if (!character.size)
                return;
            std::string code;
            for (const unsigned value : values)
                code += static_cast<char>(value);
            const auto [entry, added] = m_codes.emplace(packed(view(character)), code);
            if (added)
                return;
            // 同じ文字を表すバイト列が複数あるときは、OS の変換器が選ぶものにする。
            // 決まらなければ、先に見つけたもの
            const std::string text(view(character));
            if (encoder.encode(QString::fromStdString(text)).toStdString() == code)
                entry->second = code;
        };
        for (unsigned a = 0; a < 0x100; ++a)
            add(m_single[a], {a});
        for (unsigned i = 0; i < m_pairs.size(); ++i)
            add(m_pairs[i], {i >> 8, i & 0xFF});
        for (unsigned i = 0; i < m_triples.size(); ++i)
            add(m_triples[i], {tripleLead, i >> 8, i & 0xFF});
    }

    static Character convert(CharsetDecoder &decoder, std::initializer_list<unsigned> values)
    {
        std::string bytes;
        for (const unsigned value : values)
            bytes += static_cast<char>(value);
        return convertOne(decoder, bytes, values.size() == 1 && *values.begin() < 0x80);
    }

    std::array<Character, 0x100> m_single;
    std::vector<Character> m_pairs;   // 2バイトの文字
    std::vector<Character> m_triples; // tripleLead で始まる3バイトの文字の、後ろの2バイト
    std::unordered_map<std::uint32_t, std::string> m_codes; // packed() の値から
};

// ISO-2022-JP。エスケープシーケンスで文字集合を切り替える。
// 文字の表と、改行での切り替わり方は、CharsetDecoder の結果から調べる
class Iso2022JpCodec final : public ICharacterCodec
{
public:
    Iso2022JpCodec(std::string name, CharsetDecoder &decoder)
        : m_name(std::move(name))
    {
        const auto decode = [&decoder](const std::string &bytes) -> QString {
            decoder.resetState();
            return decoder.decode(
                QByteArrayView(bytes.data(), static_cast<qsizetype>(bytes.size())));
        };
        // ISO-2022-JP では、間に文字のないエスケープシーケンスの並びはエラーになる
        m_allowsEmpty = decode("\x1B(B\x1B(Ba") == QLatin1String("a");
        const std::pair<const char *, bool> sets[] = {
            {"\x1B(B", false},  // ASCII
            {"\x1B(J", false},  // JIS X 0201 のローマ字
            {"\x1B(I", false},  // JIS X 0201 の片仮名
            {"\x1B$@", true},   // JIS C 6226-1978
            {"\x1B$B", true},   // JIS X 0208
            {"\x1B$(D", true},  // JIS X 0212
        };
        for (const auto &[escape, wide] : sets) {
            Set set;
            set.escape = escape;
            set.wide = wide;
            bool used = false;
            for (unsigned a = 0; a < 0x80; ++a) {
                const std::string bytes = set.escape + static_cast<char>(a);
                // 2バイトの文字集合の中に現れる1バイトの文字は、改行だけを認める
                if (a != 0x1B && (!wide || a == '\n' || a == '\r'))
                    set.single[a] = convertOne(decoder, bytes, true);
                used = used || (a > 0x20 && set.single[a].size);
                if (!wide || a < first || a > last)
                    continue;
                set.pairs.resize(count * count);
                for (unsigned b = first; b <= last; ++b) {
                    Character &pair = set.pairs[(a - first) * count + b - first];
                    pair = convertOne(decoder, bytes + static_cast<char>(b), false);
                    used = used || pair.size;
                }
            }
            set.resets = decode(set.escape + "\n1\\") == QLatin1String("\n1\\");
            if (used || m_sets.empty())
                m_sets.push_back(std::move(set));
        }
    }

    // 漢字の文字集合は EUC-JP と同じなので、EUC-JP の表から作る。
    // OS の変換器は、エスケープシーケンスの扱いが Qt (ICU) と違うので使わない。
    // 細かい規則は ICU に合わせてある。ISO-2022-JP-1 だけは補助漢字も使える
    Iso2022JpCodec(std::string name, std::unique_ptr<const TableCodec> eucJp, bool supplementary)
        : m_name(std::move(name))
        , m_eucJp(std::move(eucJp))
        , m_allowsEmpty(supplementary)
    {
        const auto add = [this](const char *escape, bool wide, bool resets) -> Set & {
            Set set;
            set.escape = escape;
            set.wide = wide;
            set.resets = resets;
            for (const char c : {'\n', '\r'})
                set.single[static_cast<unsigned char>(c)] = {1, {c}};
            m_sets.push_back(std::move(set));
            return m_sets.back();
        };
        const auto addAscii = [](Set &set) {
            for (unsigned a = 0; a < 0x80; ++a) {
                if (a != 0x0E && a != 0x0F && a != 0x1B)
                    set.single[a] = encodeUtf8(a);
            }
        };
        const auto addPairs = [this](Set &set, std::string lead) {
            set.pairs.resize(count * count);
            for (unsigned i = 0; i < count * count; ++i) {
                const std::string code = lead + static_cast<char>(0x80 | (first + i / count))
                    + static_cast<char>(0x80 | (first + i % count));
                const auto *bytes = reinterpret_cast<const unsigned char *>(code.data());
                Character c;
                if (m_eucJp->next(bytes, bytes + code.size(), c) == code.size())
                    set.pairs[i] = c;
            }
        };
        addAscii(add("\x1B(B", false, true));
        Set &roman = add("\x1B(J", false, false);
        addAscii(roman);
        roman.single['\\'] = encodeUtf8(0xA5);
        roman.single['~'] = encodeUtf8(0x203E);
        Set &kana = add("\x1B(I", false, true);
        for (unsigned a = 0x21; a < 0x60; ++a)
            kana.single[a] = encodeUtf8(0xFF61 + a - 0x21);
        addPairs(add("\x1B$@", true, true), {});
        addPairs(add("\x1B$B", true, true), {});
        if (supplementary)
            addPairs(add("\x1B$(D", true, true), "\x8F");
    }

    bool canEncode() const override { return m_eucJp != nullptr; }
    bool encode(std::string_view text, std::string &bytes) const override
    {
        bytes.clear();
        int state = 0;
        const auto switchTo = [&](int next) {
            if (state != next)
                bytes += m_sets[static_cast<std::size_t>(next)].escape;
            state = next;
        };
        bool ok = true;
        while (ok && !text.empty()) {
            const std::string_view character = firstCharacter(text);
            text.remove_prefix(character.size());
            int next = 0;
            std::string code;
            if (character.size() == 1) {
                code = character;
            } else if (character == "\u00A5" || character == "\u203E") {
                next = Roman;
                code = character == "\u00A5" ? "\\" : "~";
            } else {
                code = m_eucJp->codeOf(character);
                next = code.size() == 3 ? Supplementary : Kanji;
                if (code.size() == 3)
                    code.erase(0, 1);
                for (char &c : code)
                    c = static_cast<char>(static_cast<unsigned char>(c) & 0x7F);
            }
            std::string decoded;
            int after = next;
            // 片仮名など、この文字コードでは表せない文字もある
            ok = static_cast<std::size_t>(next) < m_sets.size() && !code.empty()
                && decode(code, character.size(), decoded, after) == code.size()
                && decoded == character;
            if (ok) {
                switchTo(next);
                bytes += code;
            }
        }
        switchTo(0);
        return ok;
    }

    const std::string &name() const override { return m_name; }

    std::size_t decode(std::string_view bytes, std::size_t maxSize, std::string &text,
                       int &state) const override
    {
        text.clear();
        std::size_t at = 0;
        while (at < bytes.size()) {
            std::size_t position = at;
            int next = state;
            int escapes = 0;
            while (const std::size_t length = escapeAt(bytes.substr(position), next)) {
                position += length;
                ++escapes;
            }
            if (escapes > 1 && !m_allowsEmpty)
                break;
            if (position == bytes.size()) {
                state = next;
                return position;
            }
            const Set &set = m_sets[static_cast<std::size_t>(next)];
            const auto a = static_cast<unsigned char>(bytes[position]);
            Character c;
            std::size_t length = 1;
            if (a < 0x80)
                c = set.single[a];
            if (!c.size && set.wide && position + 1 < bytes.size()) {
                const auto b = static_cast<unsigned char>(bytes[position + 1]);
                length = 2;
                if (a >= first && a <= last && b >= first && b <= last)
                    c = set.pairs[(a - first) * count + b - first];
            }
            if (!c.size || text.size() + c.size > maxSize)
                break;
            text.append(c.bytes.data(), c.size);
            at = position + length;
            state = (a == '\n' || a == '\r') && set.resets ? 0 : next;
        }
        return at;
    }

    bool isStateful() const override { return true; }
    std::size_t escapeAt(std::string_view bytes, int &state) const override
    {
        if (bytes.empty() || bytes.front() != '\x1B')
            return 0;
        for (std::size_t i = 0; i < m_sets.size(); ++i) {
            const std::string &escape = m_sets[i].escape;
            if (bytes.substr(0, escape.size()) == escape) {
                state = static_cast<int>(i);
                return escape.size();
            }
        }
        return 0;
    }
    std::string_view escape(int state) const override { return set(state).escape; }
    bool isWide(int state) const override { return set(state).wide; }
    bool resetsAtLineBreak(int state) const override { return set(state).resets; }

private:
    // 2バイトの文字に使うバイトの範囲
    static constexpr unsigned first = 0x21;
    static constexpr unsigned last = 0x7E;
    static constexpr unsigned count = last - first + 1;

    // OS の変換器を使うときの、文字集合の番号
    enum { Roman = 1, Kanji = 4, Supplementary = 5 };

    // 切り替えられる文字集合。番号が状態になる
    struct Set
    {
        std::string escape;
        bool wide = false;
        bool resets = false;
        std::array<Character, 0x80> single;
        std::vector<Character> pairs;
    };
    const Set &set(int state) const { return m_sets[static_cast<std::size_t>(state)]; }

    std::string m_name;
    std::vector<Set> m_sets;
    std::unique_ptr<const TableCodec> m_eucJp; // OS の変換器を使うときだけ
    bool m_allowsEmpty = false;
};

std::unique_ptr<ICharacterCodec> createCodec(const std::string &name)
{
    using Encoding = QStringConverter::Encoding;
    if (const auto unicode = QStringConverter::encodingForName(QAnyStringView(name.c_str()))) {
        switch (*unicode) {
        case Encoding::Utf16LE:
            return std::make_unique<UnicodeCodec<2, false>>(name);
        case Encoding::Utf16BE:
            return std::make_unique<UnicodeCodec<2, true>>(name);
        case Encoding::Utf32LE:
            return std::make_unique<UnicodeCodec<4, false>>(name);
        case Encoding::Utf32BE:
            return std::make_unique<UnicodeCodec<4, true>>(name);
        case Encoding::Latin1:
            break;
        default:
            return nullptr; // UTF-8 は変換しなくてよい。残りはバイト順が決まらない
        }
    }
    CharsetDecoder decoder(name, CharsetUse::Table);
    if (!decoder.isValid())
        return nullptr;
    // 前の文字で意味が変わる文字コード
    const QString upper = QString::fromStdString(name).toUpper();
    for (const char *supported : {"ISO-2022-JP", "ISO-2022-JP-1", "CSISO2022JP"}) {
        if (upper != QLatin1String(supported))
            continue;
        if (!decoder.usesSystem())
            return std::make_unique<Iso2022JpCodec>(name, decoder);
        const std::string eucJp = "EUC-JP";
        CharsetDecoder eucJpDecoder(eucJp, CharsetUse::Table);
        if (!eucJpDecoder.isValid())
            return nullptr;
        return std::make_unique<Iso2022JpCodec>(
            name, std::make_unique<const TableCodec>(eucJp, eucJpDecoder),
            upper == QLatin1String("ISO-2022-JP-1"));
    }
    for (const char *prefix : {"ISO-2022", "ISO2022", "CSISO2022", "HZ", "UTF-7", "UTF7", "SCSU",
                               "BOCU", "IMAP"}) {
        if (upper.startsWith(QLatin1String(prefix)))
            return nullptr;
    }
    return std::make_unique<TableCodec>(name, decoder);
}

} // namespace

const ICharacterCodec *characterCodec(const std::string &name)
{
    static std::mutex mutex;
    static std::map<std::string, std::unique_ptr<ICharacterCodec>> codecs;
    const std::lock_guard<std::mutex> lock(mutex);
    const auto found = codecs.find(name);
    if (found != codecs.end())
        return found->second.get();
    return codecs.emplace(name, createCodec(name)).first->second.get();
}

} // namespace igusado::igusa
