#pragma once
#include <emmintrin.h>
#include <array>
#include <cstring>
#include <string_view>
#include <vector>
#include <stdexcept>
#include <cstdint>

namespace stream_key {
using U = std::uint64_t;
inline U rotate(U x) { return (x<<27) | (x>>37); }
inline U finish(U a,U b,U tail1,U tail2) {
    U h=(a^rotate(b)) + tail1 * 0x9e3779b185ebca87ULL;
    h=(h^(h>>33))*0xff51afd7ed558ccdULL;
    h=(h^tail2^(h>>29))*0xc4ceb9fe1a85ec53ULL;
    return h^(h>>32);
}
// Both source and arena may be unaligned. Never read past the key.
inline U store(char *dst, std::string_view key) {
    const char *p=key.data();
    size_t n=key.size();
    __m128i h=_mm_set_epi64x(0x524be9123ab4485bLL,static_cast<long long>(n));
    const __m128i salt=_mm_set_epi32(1099511,179428981,131071,8171713);
    for(;n>=16;n-=16,p+=16,dst+=16) {
        auto x=_mm_loadu_si128(reinterpret_cast<const __m128i*>(p));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(dst),x);
        x=_mm_xor_si128(x,salt);
        h=_mm_add_epi64(_mm_or_si128(_mm_slli_epi64(h,27),_mm_srli_epi64(h,37)),
                        _mm_mul_epu32(x,_mm_srli_epi64(x,32)));
    }
    U tail[2]{}, lanes[2];
    if(n) {std::memcpy(tail,p,n); std::memcpy(dst,tail,n);}
    std::memcpy(lanes,&h,16);
    return finish(lanes[0],lanes[1],tail[0],tail[1]);
}
inline U scalar(std::string_view key) {
    U a=key.size(), b=0x524be9123ab4485bULL;
    while(key.size()>=16) {
        std::uint32_t v[4];
        std::memcpy(v,key.data(),16);
        a=rotate(a)+U(v[0]^8171713)*(v[1]^131071);
        b=rotate(b)+U(v[2]^179428981)*(v[3]^1099511);
        key.remove_prefix(16);
    }
    U tail[2]{};
    if(!key.empty()) std::memcpy(tail,key.data(),key.size());
    return finish(a,b,tail[0],tail[1]);
}
inline bool check() {
    std::array<char,544> src{}, dst{};
    for(size_t i=0;i<src.size();++i) src[i]=char((i*157+29)&255);
    for(size_t n=0;n<=512;++n) {
        const size_t off=1+n%16;
        std::string_view key(src.data()+17-off,n);
        dst.fill(42);
        if(store(dst.data()+off,key)!=scalar(key) || std::memcmp(dst.data()+off,key.data(),n) ||
           dst[off-1]!=42 || dst[off+n]!=42) return false;
    }
    return true;
}

// Only collect within one benchmark process. One writer per native index.
// Raw keys stay in memory. Time both paths after all requests have drained.
struct Sample {
    size_t calls=0, bytes=0;
    std::vector<std::string> keys;
    void take(std::string_view key) {
        if(calls++%257) return;
        bytes+=key.size();
        if(bytes>32*1024*1024) throw std::logic_error("key sample limit");
        keys.emplace_back(key);
    }
};
inline std::array<Sample,32> samples;
inline thread_local bool wide=false;
struct Pass {
    bool old=wide;
    explicit Pass(int width){wide=width==2048;}
    ~Pass(){wide=old;}
};
} // namespace stream_key
