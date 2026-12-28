#include <algorithm>
#include <array>
#include <memory>
#include <string>

#include "openmailstudio/util/crc32.h"

#include "msg_html_rtf.h"

namespace openmailstudio::msg {
namespace {
// [MS-OXRTFCP] 2.1.2.1, 2.2.1.2. Token offsets are 12 bits, lengths 2..17.
constexpr std::string_view seed =
    "{\\rtf1\\ansi\\mac\\deff0\\deftab720{\\fonttbl;}{\\f0\\fnil \\froman \\fswiss \\fmodern "
    "\\fscript \\fdecor MS Sans SerifSymbolArialTimes New "
    "RomanCourier{\\colortbl\\red0\\green0\\blue0\r\n"
    "\\par \\pard\\plain\\f0\\fs20\\b\\i\\u\\tab\\tx";
static_assert(seed.size() == 207);
constexpr int ring = 4096, look = 17;
struct Node {
    int key = -1, parent = -1, left = -1, right = -1;
};
// The spec permits multiple equal-length matches. Synthetic native-compressor
// probes distinguish this ordered tree and successor eviction from oldest-match
// and newest-match scans, including lookahead near EOF.
struct Dictionary {
    std::array<Node, ring> nodes;
    int root = -1;
    Node& node(int k) { return nodes[k % ring]; }
    void replace(int old, int fresh) {
        int p = node(old).parent;
        if (p < 0)
            root = fresh;
        else if (node(p).left == old)
            node(p).left = fresh;
        else
            node(p).right = fresh;
        if (fresh >= 0)
            node(fresh).parent = p;
    }
    void expire(int k) {
        if (k < 0 || node(k).key != k)
            return;
        int l = node(k).left, r = node(k).right;
        if (l < 0 || r < 0)
            replace(k, l < 0 ? r : l);
        else {
            int s = r;
            while (node(s).left >= 0)
                s = node(s).left;
            if (s != r) {
                replace(s, node(s).right);
                node(s).right = r;
                node(r).parent = s;
            }
            replace(k, s);
            node(s).left = l;
            node(l).parent = s;
        }
        node(k) = Node{};
    }
    bool insert(int k, const std::string& data, int& offset, int& length, uint64_t& budget) {
        node(k) = {k, -1, -1, -1};
        if (root < 0) {
            root = k;
            return true;
        }
        for (int p = root;;) {
            if (!budget)
                return false;
            --budget;
            int n = 0;
            while (n < look && data[k + n] == data[p + n])
                ++n;
            if (n > length) {
                offset = p;
                length = n;
            }
            if (n == look) {
                replace(p, k);
                node(k).left = node(p).left;
                node(k).right = node(p).right;
                for (int c : {node(k).left, node(k).right})
                    if (c >= 0)
                        node(c).parent = k;
                node(p) = Node{};
                return true;
            }
            int& child = static_cast<uint8_t>(data[k + n]) < static_cast<uint8_t>(data[p + n])
                             ? node(p).left
                             : node(p).right;
            if (child < 0) {
                child = k;
                node(k).parent = p;
                return true;
            }
            p = child;
        }
    }
};
} // namespace
std::optional<std::vector<uint8_t>> msg_lzfu_compress(std::string_view raw) {
    if (raw.size() > kMsgRtfBytes)
        return {};
    std::string data(seed);
    data += raw;
    int end = static_cast<int>(data.size());
    for (int i = end; i < end + look; ++i)
        data.push_back(i >= ring ? data[i - ring] : 0);
    auto storage = std::make_unique<Dictionary>();
    auto& dict = *storage;
    std::vector<uint8_t> out(16);
    unsigned bit = 0;
    size_t group = 0;
    auto token = [&](bool ref, int code) {
        if (!bit) {
            group = out.size();
            out.push_back(0);
        }
        if (ref) {
            out[group] |= static_cast<uint8_t>(1u << bit);
            out.push_back(static_cast<uint8_t>(code >> 8));
        }
        out.push_back(static_cast<uint8_t>(code));
        bit = (bit + 1) % 8;
    };
    int next = static_cast<int>(seed.size());
    uint64_t budget = static_cast<uint64_t>(end) * 128;
    for (int k = 0; k < end; ++k) {
        dict.expire(k - (ring - look + 1));
        int at = 0, n = 0;
        if (!dict.insert(k, data, at, n, budget))
            return {};
        if (k != next)
            continue;
        n = std::min(n, end - k);
        if (n >= 2) {
            token(true, (at % ring) * 16 + n - 2);
            next += n;
        } else {
            token(false, static_cast<uint8_t>(data[k]));
            ++next;
        }
    }
    token(true, (end % ring) * 16);
    auto u32 = [&](size_t i, uint32_t v) {
        for (unsigned j = 0; j < 4; ++j)
            out[i + j] = static_cast<uint8_t>(v >> (j * 8));
    };
    u32(0, static_cast<uint32_t>(out.size() - 4));
    u32(4, static_cast<uint32_t>(raw.size()));
    u32(8, 0x75465a4c);
    u32(12, util::crc32({out.data() + 16, out.size() - 16}));
    return out;
}
} // namespace openmailstudio::msg
