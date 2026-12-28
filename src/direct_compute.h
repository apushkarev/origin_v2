#pragma once
#include "preview.h"
#include <d3d12.h>
#include <wrl/client.h>
#include <functional>

namespace origin {
struct DirectSpatial;
struct DirectImage {
    Microsoft::WRL::ComPtr<ID3D12Resource> rgb;
    std::shared_ptr<DirectSpatial> spatial;
};
using Plane=std::shared_ptr<DirectImage>;

// One serialized submission per group of dependent compute passes. All
// planes are read-only between passes. Temporary planes and upload buffers
// stay alive through the fence, even if the caller releases a cache entry.
class DirectBatch {
    struct State;
    State &state;
    explicit DirectBatch(State &s):state(s){}
    void dispatch(const void *code,size_t size,const void *params,size_t bytes,int count,
                  std::initializer_list<Plane> inputs,std::initializer_list<Plane> outputs);
public:
    static bool run(const std::function<void(DirectBatch &)> &build,unsigned *counter=nullptr);
    Plane upload(const void *data,size_t bytes);
    Plane blank(size_t bytes);
    Plane zeros(unsigned words);
    void copy(const Plane &plane,void *dest,size_t bytes);
    template<size_t N,class Params>
    void pass(const unsigned char (&shader)[N],const Params &p,int count,
              std::initializer_list<Plane> inputs,std::initializer_list<Plane> outputs) {
        dispatch(shader,N,&p,sizeof(p),count,inputs,outputs);
    }
};
} // namespace origin
