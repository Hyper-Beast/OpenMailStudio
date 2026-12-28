#pragma once
#include "openmailstudio/msg/body_text.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <future>
#include <mutex>
#include <thread>

namespace openmailstudio::msg::search_decode {
using util::Result;
struct Part {
    BodyKind kind=BodyKind::plain;
    uint32_t cp=0;
    bool unicode=false,more=false;
    std::vector<uint8_t> bytes;
    std::optional<util::DataError> error;
    Result<BodyText> decode(bool search,const BodyCancel& cancel) const {
        if(error) return *error;
        util::ByteView view(bytes.data(),bytes.size());
        if(!unicode) return extract_body_text(kind,view,cp,more,cancel,search);
        auto t=decode_utf16_text(view,more);
        if(!t.ok()) return t.error();
        const auto& text=t.value();
        if(text.size()>kBodyInputBytes) return util::make_error(util::ErrorKind::kUnsupported,"body.decoded_limit",0,text.size());
        return extract_body_text(kind,{reinterpret_cast<const uint8_t*>(text.data()),text.size()},65001,more,cancel,search);
    }
};
struct Packet {
    std::vector<Part> parts;
    size_t bytes() const {size_t n=0;for(const auto& p:parts) n+=p.bytes.size();return n;}
    Result<BodyText> decode(bool search,const BodyCancel& cancel) const {
        if(parts.empty()) {BodyText empty;empty.kind="plain";return empty;}
        auto first=parts[0].decode(search,cancel);
        if(parts.size()==1) return first;
        auto second=parts[1].decode(search,cancel);
        if(cancel && cancel()) return util::make_error(util::ErrorKind::kBadField,"browse.canceled",0);
        if(!first.ok() && !second.ok()) return first.error();
        const bool partial=!first.ok() || !second.ok();
        auto primary=first.ok()?first.take():second.take();
        if(partial) primary.partial(BodyGap::alternate_body);
        else {
            auto other=second.take();
            primary.complete &= other.complete;primary.gaps|=other.gaps;
            primary.encapsulated_html|=other.encapsulated_html;
            primary.possible=std::move(other.possible);
            if(!other.text.empty() && primary.text!=other.text) {
                if(primary.text.size()+other.text.size()+1<=kBodyTextBytes) {
                    primary.text.push_back('\0');primary.text+=other.text;
                } else primary.partial(BodyGap::output_limit);
            }
        }
        return primary;
    }
};
struct Decoded {Result<BodyText> body;uint64_t us;};
// Only owned message bytes reach these threads. The file handle, caches, query
// state, metrics and client cancellation callbacks stay on the reader thread.
class Pool {
    using Task=std::packaged_task<Decoded()>;
    std::mutex mutex;
    std::condition_variable wake;
    std::deque<Task> jobs;
    bool stopping=false;
    std::vector<std::thread> workers;
    void work() {
        for(;;) {
            Task job;
            {
                std::unique_lock lock(mutex);
                wake.wait(lock,[&]{return stopping || !jobs.empty();});
                if(jobs.empty()) return;
                job=std::move(jobs.front());jobs.pop_front();
            }
            job();
        }
    }
    void stop() {
        {std::lock_guard lock(mutex);stopping=true;}
        wake.notify_all();for(auto& thread:workers) if(thread.joinable()) thread.join();
    }
public:
  explicit Pool(unsigned count) {
      try {
          for (unsigned i = 0; i < count; ++i)
              workers.emplace_back([this] { work(); });
      } catch (...) {
          stop();
          throw;
      }
  }
    ~Pool(){stop();}
    std::future<Decoded> submit(Packet packet,std::shared_ptr<std::atomic_bool> abort) {
        Task job([p=std::move(packet),abort=std::move(abort)] {
            auto t=std::chrono::steady_clock::now();
            auto body=p.decode(true,[&]{return abort->load(std::memory_order_relaxed);});
            auto us=std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-t).count();
            return Decoded{std::move(body),static_cast<uint64_t>(us)};
        });
        auto f=job.get_future();
        {std::lock_guard lock(mutex);jobs.emplace_back(std::move(job));} wake.notify_one();return f;
    }
};
}
