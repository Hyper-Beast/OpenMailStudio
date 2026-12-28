#pragma once
#include <map>
#include <set>
#include <windows.h>

#include "openmailstudio/msg/browse.h"

namespace openmailstudio::cli {
// Ancestors precede children. Only source folder NIDs (never display names)
// determine ownership. Missing links and every edge in a cycle are detached.
struct RecoveryBranch {
    const msg::BrowseFolder* source = nullptr;
    size_t parent = SIZE_MAX;
    writer::FolderSummary folder;
    std::vector<size_t> children;
};
inline std::vector<RecoveryBranch> recovery_tree(const std::vector<msg::BrowseFolder>& folders,
                                                 uint32_t& last) {
    using Id = uint32_t;
    constexpr Id root = ltp::kNidRootFolder, unknown = UINT32_MAX;
    Id ipm = 0;
    std::map<Id, const msg::BrowseFolder*> by;
    std::map<Id, std::vector<Id>> children;
    for (const auto& f : folders) {
        by[f.nid] = &f;
        children[f.parent].push_back(f.nid);
        if (f.ipm_root)
            ipm = f.nid;
    }
    // Include empty user folders connected to a verified IPM root. Also retain
    // confirmed mail outside that tree and all surviving links to its ancestors.
    std::set<Id> keep;
    std::vector<Id> pending;
    if (ipm)
        pending = children[ipm];
    while (!pending.empty()) {
        auto id = pending.back();
        pending.pop_back();
        if (id == root || id == ipm || !keep.insert(id).second)
            continue;
        for (auto ch : children[id])
            pending.push_back(ch);
    }
    for (const auto& f : folders)
        if (f.normal) {
            auto id = f.nid;
            while (by.contains(id) && keep.insert(id).second) {
                id = by.at(id)->parent;
                if (id == root || id == ipm)
                    break;
            }
        }
    std::map<Id, Id> parents;
    for (auto id : keep) {
        auto& f = *by.at(id);
        // Only a verified empty system folder is represented by the scaffold.
        if (ipm && f.parent == ipm && f.wastebasket && !f.normal && children[id].empty())
            continue;
        Id parent = unknown;
        if (id != ipm && id != root) {
            if (ipm ? f.parent == ipm : f.parent == root)
                parent = 0;
            else if (f.parent != root && keep.contains(f.parent))
                parent = f.parent;
        }
        parents[id] = parent;
    }
    std::map<Id, int> state;
    for (const auto& [first, unused] : parents) {
        std::vector<Id> path;
        auto id = first;
        while (parents.contains(id) && !state[id]) {
            state[id] = 1;
            path.push_back(id);
            id = parents[id];
        }
        if (state[id] == 1)
            for (auto it = path.rbegin(); it != path.rend(); ++it) {
                parents[*it] = unknown;
                if (*it == id)
                    break;
            }
        for (auto n : path)
            state[n] = 2;
    }
    children.clear();
    for (auto [id, p] : parents)
        children[p].push_back(id);
    if (!children[unknown].empty())
        children[0].push_back(unknown);
    std::vector<RecoveryBranch> out;
    std::map<Id, size_t> indices;
    auto less = [](const std::u16string& a, const std::u16string& b) {
        return CompareStringOrdinal(reinterpret_cast<const wchar_t*>(a.c_str()), -1,
                                    reinterpret_cast<const wchar_t*>(b.c_str()), -1,
                                    TRUE) == CSTR_LESS_THAN;
    };
    std::vector<Id> queue{0};
    for (size_t j = 0; j < queue.size(); ++j) {
        auto group = queue[j];
        std::set<std::u16string, decltype(less)> names(less);
        if (!group)
            names.insert(u"Deleted Items");
        for (auto id : children[group]) {
            auto index = out.size();
            auto& b = out.emplace_back();
            b.folder.nid = static_cast<Id>(ltp::make_nid(++last, ltp::kNidTypeNormalFolder));
            if (group) {
                b.parent = indices.at(group);
                out[b.parent].children.push_back(index);
                b.folder.parent_nid = out[b.parent].folder.nid;
            } else
                b.folder.parent_nid = writer::kNidIpmsubtree;
            b.source = id == unknown ? nullptr : by.at(id);
            std::wstring nm = L"Recovered folders";
            if (b.source) {
                const auto& src = b.source->name;
                int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, src.data(),
                                            int(src.size()), nullptr, 0);
                nm.assign(n, 0);
                if (n)
                    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, src.data(), int(src.size()),
                                        nm.data(), n);
                if (nm.empty())
                    nm = L"Folder " + std::to_wstring(id);
            }
            b.folder.name.assign(nm.begin(), nm.end());
            auto suffix = L" (" + std::to_wstring(id) + L")";
            while (!names.insert(b.folder.name).second)
                b.folder.name.append(suffix.begin(), suffix.end());
            indices[id] = index;
            queue.push_back(id);
        }
    }
    return out;
}
} // namespace openmailstudio::cli
