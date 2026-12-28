#include "body_text_internal.h"
#include <array>
#include <charconv>
#include <cstring>
#include <map>
#include <optional>
#include <set>
#include <unordered_map>

#include "openmailstudio/util/crc32.h"

#include "rtf_font_preview.h"
#include "rtf_html.h"
#define NOMINMAX
#include <windows.h>

namespace openmailstudio::msg {
using namespace body_detail;
Result<std::vector<uint8_t>> decompress_rtf(ByteView bytes, BodyCancel cancel) {
    if (stopped(cancel))
        return bad("body.canceled");
    // [MS-OXRTFCP] 2.1.3.1.1 Header; 2.2.3 decompression and completion reference.
    if (bytes.size() < 16 || bytes.size() > kBodyInputBytes)
        return bad("body.rtf_header");
    if (bytes.u32(0).value() != bytes.size() - 4)
        return bad("body.rtf_size");
    const auto raw = bytes.u32(4).value(), type = bytes.u32(8).value();
    if (raw > kBodyInputBytes)
        return util::make_error(util::ErrorKind::kUnsupported, "body.rtf_expansion", 4, raw);
    if (type == 0x414c454d) {
        if (raw > bytes.size() - 16)
            return bad("body.rtf_raw_size", 4);
        return std::vector<uint8_t>(bytes.data() + 16, bytes.data() + 16 + raw);
    }
    if (type != 0x75465a4c)
        return bad("body.rtf_type", 8);
    uint32_t crc = 0; // [MS-OXRTFCP] 2.1.2.2 / 2.1.3.2: initial zero, no final XOR.
    for (size_t i = 16; i < bytes.size(); i += 4096) {
        if (stopped(cancel))
            return bad("body.canceled");
        crc = util::crc32_update(
            crc, ByteView(bytes.data() + i, std::min<size_t>(4096, bytes.size() - i)));
    }
    if (crc != bytes.u32(12).value())
        return util::make_error(util::ErrorKind::kBadCrc, "body.rtf_crc", 12, crc);
    // [MS-OXRTFCP] 2.1.2.1 dictionary prefix, 207 ASCII bytes, remainder uninitialized until
    // written.
    constexpr std::string_view initial =
        "{\\rtf1\\ansi\\mac\\deff0\\deftab720{\\fonttbl;}{\\f0\\fnil \\froman \\fswiss \\fmodern "
        "\\fscript \\fdecor MS Sans SerifSymbolArialTimes New "
        "RomanCourier{\\colortbl\\red0\\green0\\blue0\r\n\\par "
        "\\pard\\plain\\f0\\fs20\\b\\i\\u\\tab\\tx";
    static_assert(initial.size() == 207);
    std::array<uint8_t, 4096> dictionary{};
    std::copy(initial.begin(), initial.end(), dictionary.begin());
    size_t write = 207, end = 207, pos = 16;
    std::vector<uint8_t> out;
    out.reserve(raw);
    while (pos < bytes.size()) {
        if (stopped(cancel))
            return bad("body.canceled");
        auto control = bytes.data()[pos++];
        for (unsigned mask = 1; mask <= 128; mask <<= 1) {
            if (pos >= bytes.size())
                return bad("body.rtf_eof", pos);
            if (control & mask) {
                if (bytes.size() - pos < 2)
                    return bad("body.rtf_eof", pos);
                auto token =
                    static_cast<unsigned>((bytes.data()[pos] << 8) | bytes.data()[pos + 1]);
                pos += 2;
                size_t read = token >> 4;
                if (read == write) {
                    if (out.size() != raw)
                        return bad("body.rtf_raw_size", 4);
                    return out;
                }
                for (unsigned n = 0; n < (token & 15) + 2; ++n) {
                    if (read >= end || out.size() >= raw)
                        return bad("body.rtf_reference", pos - 2);
                    auto c = dictionary[read];
                    read = (read + 1) % 4096;
                    out.push_back(c);
                    dictionary.at(write) = c;
                    write = (write + 1) % 4096;
                    end = std::min(size_t(4096), end + 1);
                }
            } else {
                if (out.size() >= raw)
                    return bad("body.rtf_raw_size", pos);
                auto c = bytes.data()[pos++];
                out.push_back(c);
                dictionary.at(write) = c;
                write = (write + 1) % 4096;
                end = std::min(size_t(4096), end + 1);
            }
        }
    }
    return bad("body.rtf_completion", pos);
}

namespace {
Result<BodyText> rtf_text(std::string_view input, uint32_t codepage, BodyCancel cancel,
                          RtfFontPreview* preview = nullptr, bool search = false,
                          bool export_plain = false, bool contact_notes = false) {
    // [MSFT-RTF] 1.9.1: group-scoped state, destinations, Unicode fallback and binary runs.
    // [MS-OXRTFEX] 2.2: attachment/object destinations are never interpreted as body text.
    if (input.substr(0, 6) != "{\\rtf1" || (input.size() > 6 && input[6] >= '0' && input[6] <= '9'))
        return bad("body.rtf_signature");
    const size_t fromtext_end = (export_plain || preview) ? fromtext_marker_end(input) : 0;
    struct State {
        bool skip = false, star = false;
        unsigned uc = 1;
        uint32_t cp = 1252;
        bool fontTable = false, hidden = false;
        int definition = -1;
        RtfType type;
    } current;
    if (codepage)
        current.cp = codepage;
    std::vector<State> stack;
    RtfFontTable text_fonts;
    RtfFontTable& font_table = preview ? static_cast<RtfFontTable&>(*preview) : text_fonts;
    Output out, hidden_runs;
    out.body.kind = "rtf";
    unsigned fallback = 0;
    std::string run;
    std::vector<uint8_t> units;
    auto append = [&](std::string_view text) {
        if (current.fontTable) {
            if (preview)
                preview->name(current.definition, text);
            return;
        }
        if (preview)
            preview->append(current.type, text);
        else
            (current.hidden ? hidden_runs : out).append(text, true);
    };
    auto flush = [&]() -> util::Status {
        if (run.empty())
            return {};
        auto cp = current.cp;
        {
            int id = current.fontTable ? current.definition : current.type.font;
            auto f = font_table.fonts.find(id < 0 ? font_table.defaultFont : id);
            if (f != font_table.fonts.end() && f->second.cp)
                cp = f->second.cp;
        }
        if (cp == CP_SYMBOL && preview) {
            // An unused Symbol definition in a Word font table is harmless. Do
            // not interpret actual symbol bytes as system-codepage characters.
            if (!current.fontTable)
                return bad("preview.font_charset");
            run.clear();
            return {};
        }
        if (cp == CP_SYMBOL && !preview) {
            // Character-to-glyph mappings depend on the actual font. Do not decode
            // these bytes as Latin text or form a phrase across the unknown run.
            out.body.partial(BodyGap::rtf_symbol);
            if (search)
                append(std::string_view("\0", 1));
            else
                append("�");
            run.clear();
            return {};
        }
        auto decoded = decode_mail_text(
            ByteView(reinterpret_cast<const uint8_t*>(run.data()), run.size()), cp);
        run.clear();
        // Some generators truncate a multibyte family name. Drop only that
        // optional CSS family, preserving the font's code page for body text.
        if (!decoded.ok() && preview && current.fontTable && current.definition >= 0) {
            auto& font = font_table.fonts.at(current.definition);
            font.name.clear();
            font.invalid_name = true;
            return {};
        }
        if (!decoded.ok())
            return decoded.error();
        append(decoded.value());
        return {};
    };
    auto unicode_flush = [&]() -> util::Status {
        if (units.empty())
            return {};
        auto decoded = decode_utf16_text(ByteView(units.data(), units.size()));
        units.clear();
        if (!decoded.ok())
            return decoded.error();
        append(decoded.value());
        return {};
    };
    auto literal = [&](char c) -> util::Status {
        if (current.skip || (current.fontTable && !preview))
            return {};
        if (fallback) {
            --fallback;
            return {};
        }
        auto status = unicode_flush();
        if (!status.ok())
            return status;
        run += c;
        return {};
    };
    static const std::set<std::string> destinations = {
        "fonttbl",           "colortbl",  "stylesheet", "info",      "pict",    "object",
        "objdata",           "fldinst",   "header",     "footer",    "filetbl", "listtable",
        "listoverridetable", "datastore", "xmlnstbl",   "generator", "htmltag", "mhtmltag"};
    for (size_t i = 0; i < input.size();) {
        if (preview && preview->full)
            return bad("preview.document_limit");
        if (stopped(cancel))
            return bad("body.canceled");
        char c = input[i++];
        if (stack.empty() && i > 1) {
            if (space(c))
                continue;
            // Some value streams NUL-terminate the already closed root group.
            if (c == '\0' && input.find_first_not_of('\0', i) == input.npos)
                break;
            return bad("body.rtf_trailing", i - 1);
        }
        if (c == '{' || c == '}') {
            auto status = flush();
            if (!status.ok())
                return status.error();
            status = unicode_flush();
            if (!status.ok())
                return status.error();
            // [MSFT-RTF] 1.9.1, Unicode RTF: scope delimiters end ANSI fallback.
            fallback = 0;
            if (c == '{') {
                if (stack.size() == 128)
                    return bad("body.rtf_depth", i);
                stack.push_back(current);
            } else {
                if (stack.empty())
                    return bad("body.rtf_group", i);
                if (current.hidden != stack.back().hidden && !hidden_runs.body.text.empty())
                    hidden_runs.append(std::string_view("\0", 1), true);
                current = stack.back();
                stack.pop_back();
            }
            continue;
        }
        if (c == '\r' || c == '\n')
            continue;
        if (c != '\\') {
            auto status = literal(c);
            if (!status.ok())
                return status.error();
            continue;
        }
        if (i == input.size())
            return bad("body.rtf_escape", i);
        c = input[i++];
        if (c == '\\' || c == '{' || c == '}') {
            auto status = literal(c);
            if (!status.ok())
                return status.error();
            continue;
        }
        if (c == '\'') {
            if (i + 2 > input.size() || hex(input[i]) < 0 || hex(input[i + 1]) < 0)
                return bad("body.rtf_hex", i);
            const char byte = static_cast<char>(hex(input[i]) * 16 + hex(input[i + 1]));
            auto status = util::Status{};
            if (export_plain && !current.skip && !current.fontTable && !fallback &&
                (byte == '\r' || byte == '\n')) {
                // Each escaped control byte is a visible break in Outlook's RTF reader.
                // An escaped CR followed by an escaped LF therefore produces two lines.
                status = flush();
                if (status.ok())
                    status = unicode_flush();
                if (status.ok())
                    append("\r\n");
            } else
                status = literal(byte);
            i += 2;
            if (!status.ok())
                return status.error();
            continue;
        }
        auto status = flush();
        if (!status.ok())
            return status.error();
        if (!alpha(c) && fallback) {
            --fallback;
            continue;
        }
        if (c == '*') {
            current.star = true;
            continue;
        }
        if (!alpha(c)) {
            if (export_plain && !current.skip && (c == '~' || c == '_'))
                return util::make_error(util::ErrorKind::kUnsupported,
                                        "eml_export.rtf_text_semantics", i - 1);
            if (c == '~') {
                status = literal(' ');
                if (!status.ok())
                    return status.error();
            } else if (c == '_') {
                status = literal('-');
                if (!status.ok())
                    return status.error();
            } else if (!current.skip)
                out.body.partial(BodyGap::rtf_control);
            continue;
        }
        size_t start = i - 1;
        while (i < input.size() && alpha(input[i]))
            ++i;
        if (i - start > 32)
            return bad("body.rtf_control", start);
        auto word = std::string(input.substr(start, i - start)); // control words are case-sensitive
        int value = 0;
        bool negative = false, number = false;
        if (i < input.size() && input[i] == '-') {
            negative = true;
            ++i;
        }
        while (i < input.size() && input[i] >= '0' && input[i] <= '9') {
            number = true;
            if (value > 100000000)
                return bad("body.rtf_parameter", i);
            value = value * 10 + input[i++] - '0';
        }
        if (negative)
            value = -value;
        if (i < input.size() && input[i] == ' ')
            ++i;
        if (word == "bin") {
            if (!number || value < 0 || static_cast<size_t>(value) > input.size() - i)
                return bad("body.rtf_binary", i);
            if (fromtext_end && !current.skip && !fallback)
                return bad("eml_export.rtf_text_semantics", start);
            i += static_cast<size_t>(value);
            if (fallback)
                --fallback;
            continue;
        }
        if (fallback) {
            --fallback;
            continue;
        }
        if (fromtext_end) {
            // [MS-OXRTFEX] 2.2.2: FROMTEXT stores text directly and cannot
            // contain HTMLTAG or FROMHTML. Keep every other completeness check.
            if (word == "fromhtml" || word == "htmltag" || word == "mhtmltag" || word == "pict" ||
                word == "object" || word == "objdata" || word == "fldinst" ||
                (word == "fromtext" && i != fromtext_end))
                return bad("eml_export.rtf_text_semantics", start);
            // MSFT-RTF 1.9.1 p.13: RichEdit's \fbidis header flag selects one
            // active font. This reader tracks that font; associated-font controls
            // are not in its supported subset.
            if (stack.size() == 1 && !number && !negative &&
                ((word == "fromtext" && i == fromtext_end) ||
                 (word == "fbidis" && i < fromtext_end)))
                continue;
        }
        if (!current.skip && !current.star && word == "fonttbl") {
            current.fontTable = true;
            continue;
        }
        if (current.fontTable && !current.skip && !current.star && word == "f" && number) {
            if (value < 0 || value > 65535 || font_table.fonts.size() >= 512)
                return bad("body.font_table");
            current.definition = value;
            font_table.fonts.try_emplace(value);
            continue;
        }
        if (current.fontTable && !current.skip && !current.star && current.definition >= 0 &&
            (word == "fcharset" || word == "cpg")) {
            if (!number || value < 0)
                return bad("preview.font_charset");
            uint32_t cp = 0;
            auto& definition = font_table.fonts.at(current.definition);
            if (word == "cpg") {
                if (value == 0)
                    return bad("body.font_codepage");
                cp = static_cast<uint32_t>(value);
                definition.explicit_cp = true;
            } else if (definition.explicit_cp)
                continue;
            // MSFT-RTF 1.9.1 p.19: ANSI charset 0 is 1252, not default charset 1.
            else if (value == 0)
                cp = 1252;
            else if (value == SYMBOL_CHARSET)
                cp = CP_SYMBOL;
            else if (value != 0 && value != 1) {
                CHARSETINFO info{};
                if (value > 255 || value == SYMBOL_CHARSET ||
                    !TranslateCharsetInfo(reinterpret_cast<DWORD*>(static_cast<ULONG_PTR>(value)),
                                          &info, TCI_SRCCHARSET))
                    return bad("preview.font_charset");
                cp = info.ciACP;
            }
            definition.cp = cp;
            continue;
        }
        // [MSFT-RTF] 1.9.1 pp. 14-20: font codepages and alternate Unicode destinations
        // need additional state. Refuse these until implemented; do not silently misdecode.
        if (search && (word == "v" || word == "plain") && !current.star && !current.skip) {
            status = unicode_flush();
            if (!status.ok())
                return status.error();
            bool hide = word == "v" && (!number || value != 0);
            if (hide != current.hidden && !hidden_runs.body.text.empty())
                hidden_runs.append(std::string_view("\0", 1), true);
            current.hidden = hide;
            if (word == "v")
                continue;
        }
        if (!current.skip && !current.star &&
            (word == "fcharset" || word == "cpg" || word == "upr" || word == "v"))
            return util::make_error(util::ErrorKind::kUnsupported, "body.rtf_text_semantics",
                                    start);
        if (current.star || destinations.count(word)) {
            current.skip = true;
            current.star = false;
        }
        if (current.skip)
            continue;
        if (current.fontTable && (!preview || (word != "u" && word != "uc")))
            continue;
        if (preview && (word == "deflang" || word == "deflangfe" || word == "adeflang" ||
                        word == "viewscale" || word == "viewkind" || word == "nouicompat"))
            continue;
        if (preview && word == "objattph" && !number && !fromtext_end) {
            status = unicode_flush();
            if (!status.ok())
                return status.error();
            if (!preview->placeholder())
                return bad("preview.rtf_object", start);
            continue;
        }
        // Word writes page layout, compatibility, style and revision settings
        // even on short messages. Only ignore known display settings in the
        // preview. Field instructions remain skipped, only fldrslt is visible.
        if (preview && !fromtext_end) {
            static const std::set<std::string> formatting = {"ab",
                                                             "adeff",
                                                             "adjustright",
                                                             "aenddoc",
                                                             "af",
                                                             "afelev",
                                                             "afs",
                                                             "alang",
                                                             "allowfieldendsel",
                                                             "alntblind",
                                                             "asianbrkrule",
                                                             "aspalpha",
                                                             "aspnum",
                                                             "cachedcolbal",
                                                             "cbpat",
                                                             "cgrid",
                                                             "charrsid",
                                                             "cs",
                                                             "dbch",
                                                             "dghorigin",
                                                             "dghshow",
                                                             "dghspace",
                                                             "dgmargin",
                                                             "dgvorigin",
                                                             "dgvshow",
                                                             "dgvspace",
                                                             "donotembedlingdata",
                                                             "donotembedsysfont",
                                                             "endnhere",
                                                             "faauto",
                                                             "fcs",
                                                             "felnbrelev",
                                                             "fet",
                                                             "field",
                                                             "fldedit",
                                                             "fldrslt",
                                                             "formshade",
                                                             "ftnbj",
                                                             "ftnlytwnine",
                                                             "grfdocevents",
                                                             "gutter",
                                                             "hich",
                                                             "horzdoc",
                                                             "htmautsp",
                                                             "hwelev",
                                                             "ignoremixedcontent",
                                                             "ilfomacatclnup",
                                                             "indrlsweleven",
                                                             "insrsid",
                                                             "ipgp",
                                                             "itap",
                                                             "jcompress",
                                                             "kerning",
                                                             "krnprsnet",
                                                             "langfenp",
                                                             "lin",
                                                             "linex",
                                                             "lnbrkrule",
                                                             "loch",
                                                             "ltrsect",
                                                             "lytcalctblwd",
                                                             "lyttblrtgr",
                                                             "margb",
                                                             "margl",
                                                             "margr",
                                                             "margt",
                                                             "newtblstyruls",
                                                             "noafcnsttbl",
                                                             "nobrkwrptbl",
                                                             "nocxsptable",
                                                             "nofeaturethrottle",
                                                             "nogrowautofit",
                                                             "noindnmbrts",
                                                             "noproof",
                                                             "noqfpromote",
                                                             "notbrkcnstfrctbl",
                                                             "notcvasp",
                                                             "notvatxbx",
                                                             "outlinelevel",
                                                             "paperh",
                                                             "paperw",
                                                             "pararsid",
                                                             "relyonvml",
                                                             "rin",
                                                             "rsidroot",
                                                             "saveinvalidxml",
                                                             "sectd",
                                                             "sectdefaultcl",
                                                             "sectrsid",
                                                             "sftnbj",
                                                             "showplaceholdtext",
                                                             "showxmlerrors",
                                                             "snaptogridincell",
                                                             "spltpgpar",
                                                             "splytwnine",
                                                             "stshfbi",
                                                             "stshfdbch",
                                                             "stshfhich",
                                                             "stshfloch",
                                                             "themelang",
                                                             "themelangcs",
                                                             "themelangfe",
                                                             "trackformatting",
                                                             "trackmoves",
                                                             "useltbaln",
                                                             "usenormstyforlist",
                                                             "utinl",
                                                             "validatexml",
                                                             "widctlpar",
                                                             "wrapdefault",
                                                             "wrppunct"};
            if (word == "mmathPr") {
                current.skip = true;
                continue;
            }
            if (formatting.contains(word))
                continue;
        }
        // RTF 1.9.1 control words: only the supported text controls and formatting-only
        // subset can certify complete extraction. Unknown text/destination semantics stay partial.
        static const std::set<std::string> supported = {
            "rtf",       "ansi",        "ansicpg", "mac",    "pc",        "pca",      "uc",
            "u",         "par",         "line",    "row",    "tab",       "cell",     "emdash",
            "endash",    "bullet",      "plain",   "pard",   "deff",      "deftab",   "f",
            "fs",        "b",           "i",       "ul",     "ulnone",    "strike",   "super",
            "sub",       "nosupersub",  "cf",      "cb",     "highlight", "lang",     "langfe",
            "langnp",    "ltrch",       "rtlch",   "ltrpar", "rtlpar",    "viewkind", "viewscale",
            "widowctrl", "nowidctlpar", "keep",    "keepn",  "pagebb",    "qc",       "ql",
            "qr",        "qj",          "fi",      "li",     "ri",        "sb",       "sa",
            "sl",        "slmult",      "tx",      "trowd",  "trgaph",    "trleft",   "cellx",
            "intbl",     "fromhtml"};
        if (!supported.count(word)) {
            out.body.partial(BodyGap::rtf_control);
            status = unicode_flush();
            if (!status.ok())
                return status.error();
            continue;
        }
        if (word == "fromhtml")
            return util::make_error(util::ErrorKind::kUnsupported, "body.rtf_encapsulated", start);
        if (word == "ansicpg" && number && value > 0)
            current.cp = static_cast<uint32_t>(value);
        if (word == "mac")
            current.cp = 10000;
        if (word == "pc")
            current.cp = 437;
        if (word == "pca")
            current.cp = 850;
        if (word == "uc") {
            if (!number || value < 0 || value > 16)
                return bad("body.rtf_uc", start);
            current.uc = static_cast<unsigned>(value);
        }
        if (word == "u") {
            if (!number || value < -32768 || value > 65535)
                return bad("body.rtf_unicode", start);
            auto unit = static_cast<uint16_t>(value);
            units.push_back(static_cast<uint8_t>(unit));
            units.push_back(static_cast<uint8_t>(unit >> 8));
            fallback = current.uc;
            continue;
        }
        status = unicode_flush();
        if (!status.ok())
            return status.error();
        if (word == "deff" && number)
            font_table.defaultFont = value;
        if (word == "f" && number)
            current.type.font = value;
        if (word == "plain")
            current.type = {};
        if (preview) {
            auto& style = current.type;
            if (word == "fs" && number)
                style.halfPoints = value > 0 && value <= 3276 ? value : 0;
            if (word == "b")
                style.bold = !number || value;
            if (word == "i")
                style.italic = !number || value;
            if (word == "ul")
                style.underline = !number || value;
            if (word == "ulnone")
                style.underline = false;
        }
        if (word == "par" || word == "line" || word == "row") {
            // Outlook's contact editor terminates its last paragraph even when
            // Body does not end in a line break. Keep every preceding paragraph.
            if (contact_notes && word == "par" && stack.size() == 1) {
                auto tail = input.substr(i);
                auto end = tail.find_first_not_of("\r\n");
                if (end != tail.npos && tail[end] == '}' &&
                    tail.substr(end + 1).find_first_not_of(std::string_view("\r\n\0", 3)) ==
                        tail.npos)
                    continue;
            }
            if (export_plain || contact_notes)
                append("\r\n");
            else if (preview)
                append("\n");
            else
                (current.hidden ? hidden_runs : out).line();
        }
        if (word == "tab" || word == "cell")
            append("\t");
        if (word == "emdash")
            append("—");
        if (word == "endash")
            append("–");
        if (word == "bullet")
            append("•");
    }
    auto status = flush();
    if (!status.ok())
        return status.error();
    status = unicode_flush();
    if (!status.ok())
        return status.error();
    if (!stack.empty())
        return bad("body.rtf_group", input.size());
    if (hidden_runs.full)
        out.body.partial(BodyGap::output_limit);
    out.body.possible = std::move(hidden_runs.body.text);
    return std::move(out.body);
}
} // namespace
Result<std::string> rtf_plain_alternative(std::string_view input, uint32_t cp,
                                          const BodyCancel& cancel) {
    if (input.size() > kBodyInputBytes)
        return bad("body.input_limit");
    if (is_html_rtf(input))
        return util::make_error(util::ErrorKind::kUnsupported, "eml_export.rtf_encapsulated", 0);
    auto parsed = rtf_text(input, cp, cancel, nullptr, false, true);
    if (!parsed.ok())
        return parsed.error();
    if (!parsed.value().complete)
        return util::make_error(util::ErrorKind::kUnsupported, "eml_export.rtf_text_semantics", 0);
    return parsed.take().text;
}
Result<std::string> rtf_font_html(std::string_view input, uint32_t cp, BodyCancel cancel,
                                  bool* bitmap) {
    if (bitmap)
        *bitmap = false;
    if (input.size() > kBodyInputBytes)
        return bad("preview.document_limit");
    if (is_html_rtf(input))
        return original_rtf_html(input, cp, cancel);
    RtfFontPreview preview;
    preview.allow_bitmap = bitmap != nullptr;
    auto parsed = rtf_text(input, cp, std::move(cancel), &preview);
    if (!parsed.ok())
        return parsed.error();
    if (preview.full)
        return bad("preview.document_limit");
    if (!parsed.value().complete)
        return bad("preview.rtf_unsupported");
    if (bitmap)
        *bitmap = preview.bitmap;
    return preview.finish();
}
Result<BodyText> extract_raw_rtf(std::string_view source, uint32_t codepage, BodyCancel cancel,
                                 bool for_search, bool contact_notes) {
    if (source.size() > kBodyInputBytes)
        return bad("body.input_limit");
    if (!is_html_rtf(source))
        return rtf_text(source, codepage, cancel, nullptr, for_search, false, contact_notes);
    bool private_glyphs = false;
    auto html = original_rtf_html(source, codepage, cancel, &private_glyphs);
    if (!html.ok())
        return html.error();
    // Already UTF-8: a charset declaration in the restored HTML describes the original bytes.
    auto body = html_text(html.value(), cancel, for_search);
    if (!body.ok())
        return body.error();
    auto text = body.take();
    text.encapsulated_html = true;
    if (private_glyphs)
        text.partial(BodyGap::rtf_symbol);
    return text;
}
} // namespace openmailstudio::msg
