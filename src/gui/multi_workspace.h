#pragma once
#include <filesystem>

#include "ost2pst/util/output_directory.h"
#include "ost2pst/util/output_volume_lease.h"

#include "browse_host.h"
#include "source_catalog.h"
#include "source_stamp.h"
#include "workspace_results.h"

namespace ost2pst::gui::ws {
// STA-owned. Borrows the session's only BrowseHost while the mailbox is parked.
// Never expose local paths, raw worker tokens or snapshots to the page.
class MultiWorkspace {
  public:
    struct Source {
        std::wstring path;
        browse::SourceRef ref;
        std::string state = "suspended", error;
        uint64_t scanned = 0, matches = 0, unknown = 0, opens = 0;
        std::optional<SourceStamp> fileStamp;
        bool reusable() const {
            return fileStamp && fileStamp->change && fileStamp == SourceStamp::read(path, true);
        }
        Json counts, report;
    };
    static constexpr uint64_t maxIndexBytes = 512ull << 20;
    size_t queryLimit = 128;
    explicit MultiWorkspace(BrowseHost& owner, uint64_t cap = maxIndexBytes)
        : host(owner), catalog(owner.budget), indexBytes(std::min(cap, maxIndexBytes)) {}
    ~MultiWorkspace() { reset(); }
    void bind(HWND owner, const std::wstring& program, ViewerResources limit);
    bool add(const std::vector<std::wstring>& paths, bool extend = false);
    bool attachmentResults() const { return attachments; }
    void attach(const std::wstring& path, uint64_t generation, const std::string& digest);
    bool command(const Json& input);
    bool extract(const Json& input, const std::wstring& path);
    Json status(uint64_t offset = 0) const;
    void pump();
    void reset();
    void park();
    void resume();
    void closeSource(uint64_t id) { cancel(id, true); }
    bool writing() const { return inBatch; }
    bool running() const { return current != 0; }
    bool empty() const { return sources.empty(); }
    bool exporting() const { return running() && mode == Mode::save; }
    const Source* get(uint64_t id) const;
    void invalidate(uint64_t id, std::string error);
    bool valid(const Json& input) const;
    WorkspaceResults::Hit locate(const Json& input) const;
    uint64_t foreground = 0;
    std::string readerLanguage;
    uint64_t scratch() const { return results.bytes() + workerScratch; }
    uint64_t waiting() const { return queue.size(); }
    void resize(ViewerResources limit);

  private:
    enum class Mode { probe, query, save };
    BrowseHost& host;
    browse::SourceCatalog catalog;
    const uint64_t indexBytes;
    WorkspaceResults results;
    std::map<uint64_t, Source> sources;
    std::deque<uint64_t> queue;
    HWND window = nullptr;
    ViewerResources resources;
    std::wstring worker;
    util::OutputDirectory directory;
    std::map<uint64_t, std::string> folders;
    std::set<uint64_t> scope;
    // A folder restriction can only come from a hit in that same mailbox.
    std::map<uint64_t, WorkspaceResults::Hit> restrictions;
    Mode mode = Mode::probe;
    Json filter;
    std::string predicate;
    browse::Request search;
    uint64_t job = 0, revision = 0, current = 0, expected = 0, generation = 0, token = 0,
             through = 0, offset = 0, centerRevision = 0, workerScratch = 0, selectedKey = 0;
    bool attachments = false, inBatch = false, stopping = false;
    util::OutputVolumeLease volume;
    void beginJob();
    void next();
    void finish(std::string state, std::string error = {});
    void stop();
    void releaseVolume();
    void send(browse::Request request);
    void center(const std::string& action, uint64_t argument = 0);
    void consume(const Json& result);
    void advanceSelection(uint64_t selection);
    void cancel(uint64_t id, bool close);
    void clearHits(uint64_t id);
};
} // namespace ost2pst::gui::ws
