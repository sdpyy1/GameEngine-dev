#pragma once

#include <cstdint>
#include <initializer_list>
#define BIG_CONSTANT(x) (x##LLU)
inline uint64_t MurmurHash64A(const void* key, int len, uint64_t seed)
{
    const uint64_t m = BIG_CONSTANT(0xc6a4a7935bd1e995);
    const int r = 47;

    uint64_t h = seed ^ (len * m);

    const uint64_t* data = (const uint64_t*)key;
    const uint64_t* end = data + (len / 8);

    while (data != end)
    {
        uint64_t k = *data++;

        k *= m;
        k ^= k >> r;
        k *= m;

        h ^= k;
        h *= m;
    }

    const unsigned char* data2 = (const unsigned char*)data;

    switch (len & 7)
    {
    case 7: h ^= uint64_t(data2[6]) << 48;
    case 6: h ^= uint64_t(data2[5]) << 40;
    case 5: h ^= uint64_t(data2[4]) << 32;
    case 4: h ^= uint64_t(data2[3]) << 24;
    case 3: h ^= uint64_t(data2[2]) << 16;
    case 2: h ^= uint64_t(data2[1]) << 8;
    case 1: h ^= uint64_t(data2[0]);
        h *= m;
    };

    h ^= h >> r;
    h *= m;
    h ^= h >> r;

    return h;
}
inline uint32_t MurmurFinalize32(uint32_t Hash)
{
    Hash ^= Hash >> 16;
    Hash *= 0x85ebca6b;
    Hash ^= Hash >> 13;
    Hash *= 0xc2b2ae35;
    Hash ^= Hash >> 16;
    return Hash;
}
inline uint32_t Murmur32( std::initializer_list< uint32_t > InitList )
{
    uint32_t Hash = 0;
    for( auto Element : InitList )
    {
        Element *= 0xcc9e2d51;
        Element = ( Element << 15 ) | ( Element >> (32 - 15) );
        Element *= 0x1b873593;

        Hash ^= Element;
        Hash = ( Hash << 13 ) | ( Hash >> (32 - 13) );
        Hash = Hash * 5 + 0xe6546b64;
    }

    return MurmurFinalize32( Hash );
}
