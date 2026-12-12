#pragma once
#include <atomic>
namespace p5 {
enum Part { Other, Clone, Sort, Rank, Key, Menu, Select, Update, Replay, Dispatch,
            Queue, Card, Effect, Monster, Turn, Draw, Loop, Release, Count };
enum Phase { Plan=0, Beam=Count, Tree=2*Count, Random=3*Count };
inline thread_local std::atomic<int> tag{0};
inline int current(){return tag.load(std::memory_order_relaxed);}
struct Frame {
    int old=current();
    explicit Frame(Part p){tag.store(old-old%Count+p,std::memory_order_relaxed);}
    explicit Frame(Phase p){tag.store(p,std::memory_order_relaxed);}
    ~Frame(){tag.store(old,std::memory_order_relaxed);}
};
}
#define TRACK(k) p5::Frame p5Frame##k(p5::k)
