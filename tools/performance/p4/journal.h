#pragma once
#include "combat/StateDigest.h"
#include <unordered_map>
#include <functional>
#include <cstring>
#include "key.h"
namespace p4 {
using State=sts::BattleContext;
inline int config=0;
inline thread_local int mode=0;
struct Counts {
    long long edges=0,executed=0,moved=0,parents=0,eligibleParents=0,admitted=0;
    long long same=0,other=0,sameEdges=0,otherEdges=0,filtered=0,overflow=0;
    long long saved=0,hits=0,crossHits=0,undo=0,checks=0,deltaBytes=0,barriers=0;
};
inline thread_local Counts c;
inline void require(bool ok,const char *why) {
    if(!ok) throw std::logic_error(why);
}
inline bool eligible(const State &s) {
    return s.inputState==sts::InputState::PLAYER_NORMAL && s.outcome==sts::Outcome::UNDECIDED &&
        s.actionQueue.isEmpty() && s.actionQueue.getCapacity()==16 && !s.cardQueue.size;
}
inline std::string pack(const State &b) {
    sts::p4key::Walker w;
    w.bytes.reserve(1100);
    sts::p4key::visitBattle(w,b);
    return std::move(w.bytes);
}
inline void equal(const State &a,const State &b,const char* why) {
    require(sts::digest::stateDigest(a)==sts::digest::stateDigest(b) &&
        pack(a)==pack(b),why);
}
template<class T> bool unchanged(const T& a,const T& b) {
    static_assert(std::is_trivially_copyable_v<T>);
    return !std::memcmp(&a,&b,sizeof(T));
}
template<class T> bool unchanged(const std::vector<T>& a,const std::vector<T>& b) {
    static_assert(std::is_trivially_copyable_v<T>);
    return a.size()==b.size() && (a.empty() || !std::memcmp(a.data(),b.data(),a.size()*sizeof(T)));
}
template<class T> size_t bytes(const T& v) {return sizeof(T);}
template<class T> size_t bytes(const std::vector<T>& v) {return v.size()*sizeof(T);}
// A post-action, typed journal. Only the differing fields own a pair of values.
// No pointers into the parent's storage, and no binary moves of queues or vectors.
struct Delta {
    int payload=0;
    using Write=std::function<void(State&,bool)>;
    std::vector<Write> changes;
    template<class Get> void field(const State& before,const State& after,Get get) {
        const auto &a=get(before),&b=get(after);
        if (unchanged(a,b)) return;
        payload+=int(bytes(a)+bytes(b));
        changes.emplace_back([get,oldValue=a,newValue=b](State& s,bool forward){
            get(s)=forward?newValue:oldValue;
        });
    }
    Delta(const State& before,const State& after) {
        require(eligible(before)&&eligible(after),"journal boundary");
        changes.reserve(20);
        #define FIELD(member) field(before,after,[](auto &obj)->auto& {return obj.member;})
        #include "fields.inc"
        #undef FIELD
    }
    void apply(State& s,bool forward) const {
        require(eligible(s),"invalid cursor");
        if (forward) for(auto &write:changes) write(s,true);
        else for(auto it=changes.rbegin();it!=changes.rend();++it) (*it)(s,false);
    }
};
}
