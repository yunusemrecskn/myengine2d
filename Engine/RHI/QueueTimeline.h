#pragma once
#include <algorithm>
#include <cstdint>
#include <limits>
#include <stdexcept>

namespace RHI {
struct QueueToken {
    std::uint64_t epoch=0,serial=0;
    std::uint32_t queue=0;
};
// Serials are issued ONLY after a successful submit. A recorded frame has a
// separate pin, so an upload submitted while recording cannot retire its uses.
class QueueTimeline {
public:
    void reset(std::uint64_t epoch,std::uint32_t queue) {m_epoch=epoch;m_queue=queue;m_submitted=m_completed=0;}
    QueueToken submitted() {
        if(m_submitted==std::numeric_limits<std::uint64_t>::max()) throw std::overflow_error("Vulkan queue serial exhausted");
        return {m_epoch,++m_submitted,m_queue};
    }
    QueueToken latest() const {return {m_epoch,m_submitted,m_queue};}
    void complete(QueueToken token) {
        if(token.epoch==m_epoch && token.queue==m_queue && token.serial<=m_submitted)
            m_completed=std::max(m_completed,token.serial);
    }
    bool ready(QueueToken token) const {
        return !token.serial || (token.epoch==m_epoch && token.queue==m_queue && token.serial<=m_completed);
    }
    bool ready(QueueToken token,std::uint64_t recordedFrame,std::uint64_t completedFrame) const {
        return recordedFrame<=completedFrame && ready(token);
    }
private:
    std::uint64_t m_epoch=0,m_submitted=0,m_completed=0;
    std::uint32_t m_queue=0;
};
} // namespace RHI
