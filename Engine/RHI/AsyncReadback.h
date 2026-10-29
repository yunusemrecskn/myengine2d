#pragma once
#include "RHI/RHITypes.h"
#include "RHI/BufferBounds.h"
#include "RHI/ResourceSlots.h"
#include <algorithm>
#include <limits>
#include <unordered_map>
#include <utility>

namespace RHI {
using ReadbackHandle=std::uint32_t;
enum class ReadbackState : std::uint8_t { Invalid,Pending,Ready,Failed };
enum class ReadbackError : std::uint8_t {
    None,Unsupported,InvalidTarget,InvalidState,InvalidHandle,BudgetExceeded,BackendFailure,DeviceLost
};
struct ReadbackRequestResult {
    ReadbackHandle handle=0;
    ReadbackError error=ReadbackError::None;
    explicit operator bool() const {return handle && error==ReadbackError::None;}
};
struct ReadbackPollResult {
    ReadbackState state=ReadbackState::Invalid;
    ReadbackError error=ReadbackError::InvalidHandle;
};
struct ReadbackData {
    // RGBA8, tightly packed, row0 at the lower-left origin.
    std::vector<unsigned char> rgba;
    int width=0,height=0;
    std::size_t rowStride=0;
};
struct ReadbackCapabilities {
    bool rgba8=false,rgba16f=false,backbuffer=false,recordingFrame=false;
    ReadbackLimits limits{};
};
struct ReadbackStats {
    ReadbackLimits limits{};
    std::uint64_t stagingBytes=0,peakStagingBytes=0;
    std::uint64_t requestsStarted=0,submitAttempts=0,completed=0,failed=0,cancelled=0,deliveredBytes=0;
    std::size_t live=0,abandoned=0;
};
struct ReadbackLayout {
    int width=0,height=0;
    std::uint64_t rowStride=0,storageBytes=0,outputBytes=0;
    explicit operator bool() const {return width>0 && height>0 && storageBytes && outputBytes;}
};
inline ReadbackLayout readbackLayout(int width,int height,std::uint64_t alignment,
                                     std::uint64_t bufferLimit=std::numeric_limits<std::ptrdiff_t>::max()) {
    bufferLimit=std::min<std::uint64_t>(bufferLimit,std::numeric_limits<std::ptrdiff_t>::max());
    if(width<=0 || height<=0 || !alignment || !bufferRangeFits(std::uint64_t(width),4,bufferLimit)) return {};
    const auto row=std::uint64_t(width)*4;
    const auto padding=(alignment-row%alignment)%alignment;
    if(padding>bufferLimit-row) return {};
    const auto stride=row+padding;
    if(!bufferRangeFits(std::uint64_t(height),stride,bufferLimit)) return {};
    return {width,height,stride,stride*std::uint64_t(height),row*std::uint64_t(height)};
}

// Owner-thread table shared by native backends. Reserve metadata/budget BEFORE
// allocating or submitting GPU work, so publication cannot fail afterwards.
// Abandoned requests retain their staging and count against both limits until
// the backend observes completion; cancellation never frees pending storage.
// All byte counts describe explicit buffer spans, not physical residency or
// driver/page-pool overhead. Delivered CPU images belong to the caller.
template<class Native> class ReadbackQueue {
public:
    struct Entry {
        explicit Entry(ReadbackLayout value):layout(value) {}
        ReadbackLayout layout;
        Native native{};
        bool submitted=false,abandoned=false,poisoned=false;
        ReadbackError failure=ReadbackError::None;
    };
    using Table=std::unordered_map<ReadbackHandle,Entry>;
    bool configure(ReadbackLimits limits) {
        if(!m_entries.empty()) return false;
        m_limits=limits;return true;
    }
    ReadbackLimits limits() const {return m_limits;}
    bool enabled() const {return m_limits.stagingBytes>=4 && m_limits.requests;}
    ReadbackRequestResult reserve(ReadbackLayout layout,std::uint64_t maxOutputBytes) {
        if(!layout) return {0,ReadbackError::InvalidTarget};
        if(!enabled()) return {0,ReadbackError::Unsupported};
        if(layout.outputBytes>maxOutputBytes || m_entries.size()>=m_limits.requests ||
           m_stats.stagingBytes>m_limits.stagingBytes || layout.storageBytes>m_limits.stagingBytes-m_stats.stagingBytes)
            return {0,ReadbackError::BudgetExceeded};
        const auto handle=nextLegacyResourceHandle();if(!handle) return {0,ReadbackError::BackendFailure};
        m_entries.try_emplace(handle,layout);
        m_stats.stagingBytes+=layout.storageBytes;
        m_stats.peakStagingBytes=std::max(m_stats.peakStagingBytes,m_stats.stagingBytes);
        ++m_stats.requestsStarted;return {handle,ReadbackError::None};
    }
    Entry* get(ReadbackHandle handle) {
        const auto it=m_entries.find(handle);return it==m_entries.end()?nullptr:&it->second;
    }
    void submitted(ReadbackHandle handle) {auto* entry=get(handle);entry->submitted=true;++m_stats.submitAttempts;}
    bool abandon(ReadbackHandle handle,bool userCancellation=true) {
        auto* entry=get(handle);if(!entry || entry->abandoned) return false;
        entry->abandoned=true;++m_stats.abandoned;if(userCancellation) ++m_stats.cancelled;return true;
    }
    void fail(ReadbackHandle handle,ReadbackError error) {
        auto* entry=get(handle);if(!entry || entry->failure!=ReadbackError::None) return;
        entry->failure=error;++m_stats.failed;
    }
    // Native release must be safe: either submission never started, GPU
    // completion was observed, or device shutdown has drained/lost the queue.
    template<class Release> void erase(ReadbackHandle handle,Release release,bool delivered=false) {
        const auto it=m_entries.find(handle);if(it==m_entries.end()) return;
        auto& entry=it->second;release(entry.native);
        m_stats.stagingBytes-=entry.layout.storageBytes;
        if(entry.abandoned) --m_stats.abandoned;
        if(entry.submitted && entry.failure==ReadbackError::None) ++m_stats.completed;
        if(delivered) m_stats.deliveredBytes+=entry.layout.outputBytes;
        m_entries.erase(it);
    }
    template<class Release> void clearAfterIdle(Release release) {
        for(auto& pair:m_entries) release(pair.second.native);
        m_entries.clear();m_stats={};
    }
    ReadbackStats stats() const {auto result=m_stats;result.limits=m_limits;result.live=m_entries.size();return result;}
    bool hasAbandoned() const {return m_stats.abandoned!=0;}
    bool empty() const {return m_entries.empty();}
    Table& entries() {return m_entries;}
private:
    ReadbackLimits m_limits{};
    ReadbackStats m_stats{};
    Table m_entries;
};

// Roll back partially constructed native requests on C++ allocation/encoding
// exceptions. Submitted work is deliberately retained: unwinding is never a
// substitute for a GPU completion observation.
template<class Queue,class Release> class ReadbackReservation {
public:
    ReadbackReservation(Queue& queue,ReadbackHandle handle,Release release)
        :m_queue(queue),m_handle(handle),m_release(std::move(release)) {}
    ReadbackReservation(const ReadbackReservation&)=delete;
    ReadbackReservation& operator=(const ReadbackReservation&)=delete;
    ~ReadbackReservation() {
        const auto* entry=m_queue.get(m_handle);
        if(entry && !entry->submitted) {
            m_queue.fail(m_handle,ReadbackError::BackendFailure);
            m_queue.erase(m_handle,m_release);
        }
    }
private:
    Queue& m_queue;
    ReadbackHandle m_handle;
    Release m_release;
};
} // namespace RHI
