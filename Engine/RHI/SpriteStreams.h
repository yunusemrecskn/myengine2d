#pragma once
#include "RHI/RHITypes.h"
#include "RHI/BufferBounds.h"
#include <algorithm>
#include <cstring>
#include <deque>
#include <vector>

// Only range history is retained: canonical CPU data belongs to the caller.
// Reusing an older completed GPU version must replay the union of all changes
// it missed, even when this call changed only the other stream.
class SpriteStreamHistory {
public:
    struct Ranges {
        std::vector<InstanceRange> transforms, appearances;
    };
    static bool validUpdate(const SpriteStreamUpdate& update) {
        if (!RHI::bufferRangeFits(update.count, sizeof(SpriteTransform),
                                 static_cast<std::uint64_t>(std::numeric_limits<std::ptrdiff_t>::max()))) return false;
        if (update.count && (!update.transforms || !update.appearances)) return false;
        auto valid = [&](const InstanceRange* data, size_t count) {
            if (count && !data) return false;
            for (size_t i=0;i<count;++i)
                if (data[i].first > update.count || data[i].count > update.count-data[i].first) return false;
            return true;
        };
        return valid(update.transformRanges,update.transformRangeCount) && valid(update.appearanceRanges,update.appearanceRangeCount);
    }
    bool record(const SpriteStreamUpdate& update) {
        if(!validUpdate(update)) return false;
        if(m_count!=update.count) m_changes.clear();
        Change change; change.revision=++m_revision;
        if (m_count!=update.count || m_revision==1) {
            change.ranges.transforms={{0,update.count}};
            change.ranges.appearances={{0,update.count}};
        } else {
            if(update.transformRangeCount) change.ranges.transforms.assign(update.transformRanges,update.transformRanges+update.transformRangeCount);
            if(update.appearanceRangeCount) change.ranges.appearances.assign(update.appearanceRanges,update.appearanceRanges+update.appearanceRangeCount);
        }
        m_count=update.count; m_changes.push_back(std::move(change));
        if(m_changes.size()>32) m_changes.pop_front();
        return true;
    }
    Ranges since(std::uint64_t revision) const {
        Ranges result;
        if(revision==m_revision) return result;
        if(!revision || m_changes.empty() || revision+1<m_changes.front().revision) {
            result.transforms={{0,m_count}}; result.appearances={{0,m_count}}; return result;
        }
        for(const auto& change:m_changes) if(change.revision>revision) {
            result.transforms.insert(result.transforms.end(),change.ranges.transforms.begin(),change.ranges.transforms.end());
            result.appearances.insert(result.appearances.end(),change.ranges.appearances.begin(),change.ranges.appearances.end());
        }
        coalesce(result.transforms,m_count); coalesce(result.appearances,m_count);
        return result;
    }
    static void coalesce(std::vector<InstanceRange>& ranges,size_t count) {
        ranges.erase(std::remove_if(ranges.begin(),ranges.end(),[](const auto& r){return !r.count;}),ranges.end());
        std::sort(ranges.begin(),ranges.end(),[](const auto& a,const auto& b){return a.first<b.first;});
        size_t size=0;
        for(const auto r:ranges) {
            if(size && r.first<=ranges[size-1].first+ranges[size-1].count) {
                auto& last=ranges[size-1]; last.count=std::max(last.first+last.count,r.first+r.count)-last.first;
            } else ranges[size++]=r;
        }
        ranges.resize(size);
        if(size>32) ranges={{0,count}};
    }
    // Copy into a safe mapped GPU version; return exact API upload bytes.
    static std::uint64_t copy(void* destination,const void* source,size_t stride,const std::vector<InstanceRange>& ranges) {
        std::uint64_t bytes=0;
        for(const auto r:ranges) if(r.count) {
            const size_t n=r.count*stride;
            std::memcpy(static_cast<char*>(destination)+r.first*stride,
                        static_cast<const char*>(source)+r.first*stride,n);
            bytes+=n;
        }
        return bytes;
    }
    size_t count() const {return m_count;}
    std::uint64_t revision() const {return m_revision;}
private:
    struct Change {std::uint64_t revision=0;Ranges ranges;};
    std::deque<Change> m_changes;
    size_t m_count=0;
    std::uint64_t m_revision=0;
};
