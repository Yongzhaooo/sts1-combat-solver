#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#undef near
#include <thread>
#include <random>
#include "probe.h"
namespace p5 {
inline int rate=0;
// One observer for this plan. Waiting on a separate event permits immediate
// shutdown even when a call is shorter than one sample.
struct Observer {
    HANDLE worker=nullptr, timer=nullptr, stop=nullptr;
    std::thread thread;
    unsigned long long cycles[4*Count]{}, missed=0;
    int hits[4*Count]{}, errors=0;
    bool ready=false;
    Observer(){
        if(!rate)return;
        worker=OpenThread(THREAD_QUERY_LIMITED_INFORMATION,FALSE,GetCurrentThreadId());
        timer=CreateWaitableTimerExW(nullptr,nullptr,2,TIMER_ALL_ACCESS);
        stop=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        if(!worker||!timer||!stop)throw std::runtime_error("observer init");
        auto *local=&tag;
        thread=std::thread([this,local]{
            std::minstd_rand rng(GetThreadId(worker));
            unsigned long long last=0,now=0;
            if(!QueryThreadCycleTime(worker,&last)){++errors;return;}
            HANDLE handles[]={stop,timer};
            for(;;){
                LARGE_INTEGER due;
                due.QuadPart=-10LL*(rate/2+int(rng()%rate));
                if(!SetWaitableTimer(timer,&due,0,nullptr,nullptr,FALSE)){++errors;return;}
                DWORD rc=WaitForMultipleObjects(2,handles,FALSE,INFINITE);
                int k=local->load(std::memory_order_relaxed);
                if(!QueryThreadCycleTime(worker,&now)||now<last){++errors;return;}
                if(rc==WAIT_OBJECT_0){missed=now-last;return;}
                if(rc!=WAIT_OBJECT_0+1){++errors;return;}
                if(now>last){cycles[k]+=now-last;++hits[k];}
                last=now;
            }
        });
    }
    void finish(){
        if(thread.joinable()){SetEvent(stop);thread.join();}
    }
    ~Observer(){
        finish();
        for(auto h:{stop,timer,worker})if(h)CloseHandle(h);
    }
    py::dict report(){
        finish();
        if(errors||current()!=0)throw std::runtime_error("invalid samples");
        py::dict row,bins;
        const char *phases[]={"plan","beam","tree","random"};
        const char *parts[]={"other","clone","sort","rank","key","menu","select","update","replay","dispatch",
            "queue","card","effect","monster","turn","draw","loop","release"};
        int n=0;
        for(int i=0;i<4*Count;++i)if(hits[i]){
            auto key=std::string(phases[i/Count])+"."+parts[i%Count];
            bins[py::str(key)]=py::make_tuple(hits[i],cycles[i]);n+=hits[i];
        }
        row["bins"]=bins;row["samples"]=n;row["tail"]=missed;
        return row;
    }
};
}
