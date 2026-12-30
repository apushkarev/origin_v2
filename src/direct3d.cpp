// Direct3D 12 compute on the development worker. Qt owns presentation.
// Each SceneBuffer owns its immutable image on the GPU. Submission and scratch
// storage are shared, including when the filmstrip and viewer render together.
#include "preview_params.h"
#include "sensor_params.h"
#include "direct_compute.h"
#include "clearWords_dxil.h"
#include "classifySites_dxil.h"
#include <unordered_map>
#include <QDebug>
#include <QElapsedTimer>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <bit>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include "preview_dxil.h"
#include "camera_dxil.h"
#include "sensor_dxil.h"

namespace origin {
using Microsoft::WRL::ComPtr;
struct SensorSource {
    ComPtr<ID3D12Resource> pixels,flags,hints;
};
namespace {
static_assert(sizeof(SensorParams)==240 && sizeof(Projection)==60);
static_assert(sizeof(ScenePixel)==12 && sizeof(Sample)==36 && sizeof(PreviewSegment)==24);
static_assert(sizeof(CameraUniforms)==832 && sizeof(CameraTransfer)==(kPqIntervals+kInverseIntervals+2)*4);
static_assert(sizeof(PreviewUniforms)==280 && sizeof(QRgb)==4);

void check(HRESULT hr) {
    if(FAILED(hr))throw std::runtime_error(QString("HRESULT 0x%1").arg(UINT(hr),8,16,QChar('0')).toStdString());
}
using Resource=ComPtr<ID3D12Resource>;
using Pipeline=ComPtr<ID3D12PipelineState>;
struct Buffer {
    Resource data;
    size_t capacity=0;
    void put(const void *source,size_t bytes,size_t padding=0) const {
        void *dest=nullptr;
        const D3D12_RANGE empty{};
        check(data->Map(0,&empty,&dest));
        std::memcpy(dest,source,bytes);
        if(padding)std::memset(static_cast<uchar *>(dest)+bytes,0,padding);
        const D3D12_RANGE written{0,bytes+padding};
        data->Unmap(0,&written);
    }
};
struct Readback {
    ID3D12Resource *resource;
    void *data=nullptr;
    Readback(Buffer &buffer,size_t bytes):resource(buffer.data.Get()) {
        D3D12_RANGE read{0,bytes};
        check(resource->Map(0,&read,&data));
    }
    ~Readback() {
        const D3D12_RANGE empty{};
        resource->Unmap(0,&empty);
    }
};

struct Device {
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> commands;
    ComPtr<ID3D12Fence> fence;
    ComPtr<ID3D12RootSignature> root;
    Pipeline preview,camera,sensorPass;
    std::unordered_map<const void *,Pipeline> kernels;
    Buffer constants;
    struct Table {
        std::weak_ptr<const Anchor> anchor;
        Resource cube;
    } tables[2];
    int nextTable=0;
    Resource transfer;
    Buffer transferUpload,cubeUpload;
    HANDLE event=nullptr;
    UINT64 serial=0;
    Buffer params,upload,aux,curves,zero,result,read;
    bool failed=false;
    std::mutex lock;

    ~Device() {if(event)CloseHandle(event);}
    Pipeline makePipeline(const void *shader,size_t size) {
        D3D12_COMPUTE_PIPELINE_STATE_DESC desc{};
        desc.pRootSignature=root.Get();
        desc.CS={shader,size};
        Pipeline pipeline;
        check(device->CreateComputePipelineState(&desc,IID_PPV_ARGS(&pipeline)));
        return pipeline;
    }
    void initialize() {
        ComPtr<IDXGIFactory6> factory;
        check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
        DXGI_ADAPTER_DESC1 info{};
        for(UINT i=0;;++i) {
            ComPtr<IDXGIAdapter1> adapter;
            check(factory->EnumAdapterByGpuPreference(i,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter)));
            check(adapter->GetDesc1(&info));
            if(info.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)continue;
            if(SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_12_0,IID_PPV_ARGS(&device))))break;
        }
        D3D12_COMMAND_QUEUE_DESC q{};
        q.Type=D3D12_COMMAND_LIST_TYPE_COMPUTE;
        check(device->CreateCommandQueue(&q,IID_PPV_ARGS(&queue)));
        check(device->CreateCommandAllocator(q.Type,IID_PPV_ARGS(&allocator)));
        check(device->CreateCommandList(0,q.Type,allocator.Get(),nullptr,IID_PPV_ARGS(&commands)));
        check(commands->Close());
        check(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)));
        event=CreateEventW(nullptr,FALSE,FALSE,nullptr);
        if(!event)throw std::runtime_error("Cannot create Direct3D fence event");
        // t0 parameters, t1..t3 inputs, u0..u3 outputs, t4 extra input.
        D3D12_ROOT_PARAMETER slots12[9]{};
        for(UINT i=0;i<8;++i) {
            slots12[i].ParameterType=i<4?D3D12_ROOT_PARAMETER_TYPE_SRV:D3D12_ROOT_PARAMETER_TYPE_UAV;
            slots12[i].Descriptor.ShaderRegister=i%4;
            slots12[i].ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
        }
        slots12[8].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;
        slots12[8].Descriptor.ShaderRegister=4;
        slots12[8].ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
        D3D12_ROOT_SIGNATURE_DESC desc{9,slots12,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_NONE};
        ComPtr<ID3DBlob> signature;
        check(D3D12SerializeRootSignature(&desc,D3D_ROOT_SIGNATURE_VERSION_1,&signature,nullptr));
        check(device->CreateRootSignature(0,signature->GetBufferPointer(),signature->GetBufferSize(),IID_PPV_ARGS(&root)));
        preview=makePipeline(previewDxil,sizeof(previewDxil));
        try {
            camera=makePipeline(cameraDxil,sizeof(cameraDxil));
        } catch(const std::exception &e) {
            qWarning()<<"Direct3D camera pipeline unavailable, using CPU camera conversion:" <<e.what();
        }
        if(camera) {
            try {
                sensorPass=makePipeline(sensorDxil,sizeof(sensorDxil));
            } catch(const std::exception &e) {
                qWarning()<<"Direct3D reconstruction unavailable, using CPU sensor:" <<e.what();
            }
        }
        qInfo().noquote()<<"Direct3D 12 preview on"<<QString::fromWCharArray(info.Description);
    }

    Resource create(size_t bytes,D3D12_HEAP_TYPE heap,D3D12_RESOURCE_STATES state,bool writable=false) {
        D3D12_HEAP_PROPERTIES props{};
        props.Type=heap;
        props.CreationNodeMask=props.VisibleNodeMask=1;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width=bytes;
        desc.Height=desc.DepthOrArraySize=desc.MipLevels=1;
        desc.SampleDesc.Count=1;
        desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        if(writable)desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        Resource r;
        check(device->CreateCommittedResource(&props,D3D12_HEAP_FLAG_NONE,&desc,state,nullptr,IID_PPV_ARGS(&r)));
        return r;
    }
    void write(Buffer &b,const void *data,size_t bytes) {
        if(b.capacity<bytes)b={create(bytes,D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ),bytes};
        b.put(data,bytes);
    }
    void transition(ID3D12Resource *r,D3D12_RESOURCE_STATES from,D3D12_RESOURCE_STATES to) {
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={r,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,from,to};
        commands->ResourceBarrier(1,&barrier);
    }
    void begin(Pipeline &shader,size_t bytes,size_t statusBytes,size_t extraRead=0) {
        if(zero.capacity<statusBytes) {
            std::vector<unsigned> clear(statusBytes/sizeof(unsigned));
            write(zero,clear.data(),statusBytes);
        }
        if(result.capacity<bytes)
            result={create(bytes,D3D12_HEAP_TYPE_DEFAULT,D3D12_RESOURCE_STATE_COPY_DEST,true),bytes};
        const size_t readBytes=bytes+extraRead;
        if(read.capacity<readBytes)
            read={create(readBytes,D3D12_HEAP_TYPE_READBACK,D3D12_RESOURCE_STATE_COPY_DEST),readBytes};
        check(allocator->Reset());
        check(commands->Reset(allocator.Get(),shader.Get()));
        commands->SetComputeRootSignature(root.Get());
        commands->CopyBufferRegion(result.data.Get(),0,zero.data.Get(),0,statusBytes);
        transition(result.data.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    }
    Resource uploadData(Buffer &staging,const void *source,size_t bytes) {
        // Raw SRVs read whole words even for odd-width photos. Allocate a
        // padded final word without reading beyond the source vector.
        const size_t aligned=(bytes+3)&~size_t(3);
        if(staging.capacity<aligned)
            staging={create(aligned,D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ),aligned};
        staging.put(source,bytes,aligned-bytes);
        bytes=aligned;
        auto data=create(bytes,D3D12_HEAP_TYPE_DEFAULT,D3D12_RESOURCE_STATE_COPY_DEST);
        commands->CopyBufferRegion(data.Get(),0,staging.data.Get(),0,bytes);
        transition(data.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        return data;
    }
    void submit(size_t bytes,ID3D12Resource *samples=nullptr,size_t offset=0) {
        transition(result.data.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE);
        commands->CopyBufferRegion(read.data.Get(),0,result.data.Get(),0,bytes);
        if(samples) {
            commands->CopyBufferRegion(samples,0,result.data.Get(),offset,samples->GetDesc().Width);
            transition(samples,D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        }
        transition(result.data.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_COPY_DEST);
        check(commands->Close());
        ID3D12CommandList *lists[]={commands.Get()};
        queue->ExecuteCommandLists(1,lists);
        check(queue->Signal(fence.Get(),++serial));
        if(fence->GetCompletedValue()<serial) {
            check(fence->SetEventOnCompletion(serial,event));
            if(WaitForSingleObject(event,INFINITE)!=WAIT_OBJECT_0)
                throw std::runtime_error("Direct3D fence wait failed");
        }
        if(fence->GetCompletedValue()==UINT64_MAX)check(device->GetDeviceRemovedReason());
    }
    // Callback runs only while the shared upload and readback buffers are idle.
    template<class Job> bool run(Job job) {
        std::lock_guard guard(lock);
        if(failed)return false;
        try {
            if(!device)initialize();
            return job();
        } catch(const std::exception &e) {
            failed=true;
            qWarning()<<"Direct3D 12 unavailable, using CPU:" <<e.what();
            return false;
        }
    }

    std::shared_ptr<DirectImage> reconstruct(std::shared_ptr<SensorSource> &source,
            const RawPhoto &raw,const SensorParams &p,QImage &mask,std::span<ScenePixel> mirror,bool overlay) {
        if(!sensorPass)return {};
        QElapsedTimer timer;
        timer.start();
        const size_t count=size_t(p.w)*p.h,bytes=count*sizeof(ScenePixel);
        const size_t statusBytes=(1+(count+31)/32)*sizeof(unsigned);
        auto rgb=create(bytes,D3D12_HEAP_TYPE_DEFAULT,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,true);
        write(params,&p,sizeof(p));
        begin(sensorPass,statusBytes,statusBytes,mirror.size_bytes());

        // The immutable planes live with the photo. Upload all three once,
        // including hints when the first preview has recovery disabled.
        const bool reuse=bool(source);
        Buffer pixels,flags,hints;
        auto planes=source;
        if(!planes) {
            planes=std::make_shared<SensorSource>();
            planes->pixels=uploadData(pixels,raw.pixels.data(),raw.pixels.size()*sizeof(quint16));
            planes->flags=uploadData(flags,raw.flags.data(),raw.flags.size());
        }
        // Regional hints become available after the initial site mask.
        if(!planes->hints) {
            planes->hints=raw.highlightMap.empty()?planes->pixels:
                uploadData(hints,raw.highlightMap.data(),raw.highlightMap.size()*sizeof(float));
        }
        commands->SetComputeRootShaderResourceView(0,params.data->GetGPUVirtualAddress());
        commands->SetComputeRootShaderResourceView(1,planes->pixels->GetGPUVirtualAddress());
        commands->SetComputeRootShaderResourceView(2,planes->flags->GetGPUVirtualAddress());
        commands->SetComputeRootShaderResourceView(3,planes->hints->GetGPUVirtualAddress());
        commands->SetComputeRootUnorderedAccessView(4,rgb->GetGPUVirtualAddress());
        commands->SetComputeRootUnorderedAccessView(5,result.data->GetGPUVirtualAddress());
        commands->Dispatch((p.w+15)/16,(p.h+7)/8,1);
        auto state=D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        if(!mirror.empty()) {
            transition(rgb.Get(),state,D3D12_RESOURCE_STATE_COPY_SOURCE);
            state=D3D12_RESOURCE_STATE_COPY_SOURCE;
            commands->CopyBufferRegion(read.data.Get(),statusBytes,rgb.Get(),0,bytes);
        }
        transition(rgb.Get(),state,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        submit(statusBytes);
        source=std::move(planes);
        Readback mapped(read,statusBytes+mirror.size_bytes());
        const auto *status=static_cast<const unsigned *>(mapped.data);
        if(status[0])return {};
        if(overlay) {
            mask=QImage(p.w,p.h,QImage::Format_Grayscale8);
            if(mask.isNull())return {};
            for(int y=0;y<p.h;++y) {
                auto *line=mask.scanLine(y);
                for(int x=0;x<p.w;++x) {
                    unsigned i=y*p.w+x;
                    line[x]=(status[1+(i>>5)]&(1u<<(i&31)))?255:0;
                }
            }
        }
        if(!mirror.empty())std::memcpy(mirror.data(),static_cast<const uchar *>(mapped.data)+statusBytes,bytes);
        if(qEnvironmentVariableIsSet("ORIGIN_PREVIEW_TRACE"))
            qInfo()<<"Direct3D 12 sensor"<<QSize(p.w,p.h)<<raw.cfa()<<"recovery"<<p.recovery
                   <<(reuse?"cached RAW":"uploaded RAW")<<timer.nsecsElapsed()/1e6<<"ms";
        return std::make_shared<DirectImage>(DirectImage{std::move(rgb)});
    }

    // Prepare the immutable resources in the same command list as the
    // camera pass. Distinct staging buffers stay alive until the fence.
    ID3D12Resource *profileTable(const std::shared_ptr<const Anchor> &anchor) {
        if(!transfer) {
            CameraTransfer values;
            previewParams::initTransfer(values);
            transfer=uploadData(transferUpload,&values,sizeof(values));
        }
        if(!anchor)return nullptr;
        for(auto &entry:tables)
            if(entry.anchor.lock()==anchor)return entry.cube.Get();
        auto &slot=tables[nextTable];
        nextTable=1-nextTable;
        slot={anchor,uploadData(cubeUpload,anchor->cube.data(),anchor->cube.size()*sizeof(float))};
        return slot.cube.Get();
    }

    std::shared_ptr<DirectImage> convert(std::shared_ptr<DirectImage> &sensor,
            std::span<ScenePixel> pixels,const std::shared_ptr<const Anchor> &anchor,
            Vec multiplier,Matrix tint,double &fraction,std::span<unsigned> extensionMask,
            bool xyz,int first,int length,size_t n) {
        if(!camera)return {};
        QElapsedTimer timer;
        timer.start();
        const bool reuse=bool(sensor);
        const size_t bytes=n*sizeof(ScenePixel),words=(n+31)/32;
        const size_t statusBytes=(words+1)*sizeof(unsigned);
        auto p=previewParams::cameraParams(n,anchor,multiplier,tint,xyz,first,length);
        write(params,&p,sizeof(p));
        auto rgb=create(bytes,D3D12_HEAP_TYPE_DEFAULT,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,true);
        begin(camera,statusBytes,statusBytes,pixels.size_bytes());
        auto *cube=profileTable(anchor);
        if(!sensor)
            sensor=std::make_shared<DirectImage>(DirectImage{uploadData(upload,pixels.data(),bytes)});
        commands->SetComputeRootShaderResourceView(0,params.data->GetGPUVirtualAddress());
        commands->SetComputeRootShaderResourceView(1,sensor->rgb->GetGPUVirtualAddress());
        commands->SetComputeRootShaderResourceView(2,(cube?cube:sensor->rgb.Get())->GetGPUVirtualAddress());
        commands->SetComputeRootShaderResourceView(3,transfer->GetGPUVirtualAddress());
        commands->SetComputeRootUnorderedAccessView(4,rgb->GetGPUVirtualAddress());
        commands->SetComputeRootUnorderedAccessView(5,result.data->GetGPUVirtualAddress());
        // Split long buffers across rows of 256 groups of 256 threads.
        commands->Dispatch(std::min(256,(p.count+255)/256),(p.count+65535)/65536,1);
        // Export strips stay on the GPU through grading and film. Preview
        // retains a host copy for histograms, analysis and mixed CPU paths.
        auto state=D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        if(!pixels.empty()) {
            transition(rgb.Get(),state,D3D12_RESOURCE_STATE_COPY_SOURCE);
            state=D3D12_RESOURCE_STATE_COPY_SOURCE;
            commands->CopyBufferRegion(read.data.Get(),statusBytes,rgb.Get(),0,bytes);
        }
        transition(rgb.Get(),state,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        submit(statusBytes);
        Readback mapped(read,statusBytes+pixels.size_bytes());
        const auto *status=static_cast<const unsigned *>(mapped.data);
        if(status[0])return {};
        size_t count=0;
        for(size_t i=0;i<words;++i)count+=std::popcount(status[i+1]);
        fraction=double(count)/(p.end-p.first);
        if(!extensionMask.empty())std::memcpy(extensionMask.data(),status+1,words*sizeof(unsigned));
        if(!pixels.empty())std::memcpy(pixels.data(),status+1+words,bytes);
        if(qEnvironmentVariableIsSet("ORIGIN_PREVIEW_TRACE"))
            qInfo()<<"Direct3D 12 camera"<<(anchor?anchor->id:"matrix")<<p.count
                   <<(reuse?"cached RGB":"uploaded RGB")<<timer.nsecsElapsed()/1e6<<"ms";
        return std::make_shared<DirectImage>(DirectImage{std::move(rgb)});
    }

    bool render(std::shared_ptr<DirectImage> &cache,const PreviewPass &job,QImage &image,QPoint dest,
                std::vector<int> &recheck) {
        PreviewUniforms p{};
        std::vector<PreviewSegment> segments;
        previewParams::configure(job,p,segments);
        p.monitor=int(job.monitor);
        const size_t count=size_t(p.width)*p.height;
        const size_t traces=job.overview?size_t((p.width+p.sx-1)/p.sx)*((p.height+p.sy-1)/p.sy):0;
        // The first word records shader failure, followed by one bit per
        // scope sample for ill-conditioned scene values. All views share
        // one transfer, at aligned offsets.
        const size_t words=(traces+31)/32;
        const auto align=[](size_t x){return (x+255)&~size_t(255);};
        const size_t pixels=align((words+1)*sizeof(unsigned)),trace=align(pixels+count*4),skin=align(trace+traces*sizeof(Sample));
        const size_t bytes=skin+(p.monitor?count*4:4);
        const bool reused=bool(cache);
        QElapsedTimer timer;
        timer.start();
        begin(preview,bytes,pixels);
        if(!cache)cache=std::make_shared<DirectImage>(DirectImage{uploadData(upload,job.input.data(),job.input.size_bytes())});
        write(params,&p,sizeof(p));
        if(!job.gains.empty())write(aux,job.gains.data(),job.gains.size_bytes());
        if(segments.empty())segments.emplace_back();
        write(curves,segments.data(),segments.size()*sizeof(PreviewSegment));
        auto out=result.data->GetGPUVirtualAddress();
        commands->SetComputeRootShaderResourceView(0,params.data->GetGPUVirtualAddress());
        commands->SetComputeRootShaderResourceView(1,cache->rgb->GetGPUVirtualAddress());
        auto *gain=job.directGains?job.directGains->rgb.Get():(p.hasGains?aux:zero).data.Get();
        commands->SetComputeRootShaderResourceView(2,gain->GetGPUVirtualAddress());
        commands->SetComputeRootShaderResourceView(3,curves.data->GetGPUVirtualAddress());
        commands->SetComputeRootUnorderedAccessView(4,out+pixels);
        commands->SetComputeRootUnorderedAccessView(5,out+trace);
        commands->SetComputeRootUnorderedAccessView(6,out+skin);
        commands->SetComputeRootUnorderedAccessView(7,out);
        commands->Dispatch((p.width+15)/16,(p.height+15)/16,1);
        // Keep a frame-owned copy for scope changes without re-uploading
        // the displayed grid. The shared render target is reused next frame.
        Resource samples;
        if(traces)samples=create(traces*sizeof(Sample),D3D12_HEAP_TYPE_DEFAULT,D3D12_RESOURCE_STATE_COPY_DEST);
        submit(bytes,samples.Get(),trace);
        Readback mapped(read,bytes);
        if(*static_cast<const unsigned *>(mapped.data))return false;
        auto *src=static_cast<const uchar *>(mapped.data);
        if(job.overview) {
            auto *mask=static_cast<const unsigned *>(mapped.data)+1;
            for(size_t i=0;i<words;++i)
                for(unsigned bits=mask[i];bits;bits&=bits-1)
                    recheck.push_back(int(32*i+std::countr_zero(bits)));
            job.overview->scope=std::make_shared<ScopeStorage>();
            // Rare log-domain corrections change a few samples on the CPU.
            // In that case the first scope uploads the corrected grid once.
            if(recheck.empty())job.overview->scope->direct=std::make_shared<DirectImage>(DirectImage{std::move(samples)});
            job.overview->samples.resize(qsizetype(traces));
            std::memcpy(job.overview->samples.data(),src+trace,traces*sizeof(Sample));
        }
        for(int y=0;y<p.height;++y) {
            std::memcpy(image.scanLine(dest.y()+y)+4*dest.x(),src+pixels+4*y*p.width,4*p.width);
            if(p.monitor)std::memcpy(job.skin->scanLine(dest.y()+y)+4*dest.x(),src+skin+4*y*p.width,4*p.width);
        }
        if(qEnvironmentVariableIsSet("ORIGIN_PREVIEW_TRACE"))
            qInfo()<<"Direct3D 12 preview"<<job.area.size()<<(reused?"cached AP1":"uploaded AP1")
                   <<bytes<<"bytes read back,"<<timer.nsecsElapsed()/1e6<<"ms";
        return true;
    }
};

Device &backend() {
    static Device device;
    return device;
}
} // namespace

bool directDoublePrecision() {
    auto &d=backend();
    return d.run([&]{
        D3D12_FEATURE_DATA_D3D12_OPTIONS caps{};
        return SUCCEEDED(d.device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS,&caps,sizeof(caps))) &&
               caps.DoublePrecisionFloatShaderOps;
    });
}

struct DirectBatch::State {
    struct Copy {Plane plane;void *dest;size_t bytes;};
    std::vector<Copy> copies;
    std::vector<Plane> planes;
    std::vector<Buffer> uploads;
    std::vector<uchar> params;
};

Plane DirectBatch::blank(size_t bytes) {
    auto plane=std::make_shared<DirectImage>();
    plane->rgb=backend().create(bytes,D3D12_HEAP_TYPE_DEFAULT,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,true);
    state.planes.push_back(plane);
    return plane;
}
Plane DirectBatch::zeros(unsigned words) {
    auto plane=blank(size_t(words)*sizeof(unsigned));
    pass(clearWordsDxil,words,int(words),{},{plane});
    return plane;
}
Plane DirectBatch::upload(const void *data,size_t bytes) {
    auto plane=std::make_shared<DirectImage>();
    plane->rgb=backend().uploadData(state.uploads.emplace_back(),data,bytes);
    state.planes.push_back(plane);
    return plane;
}
void DirectBatch::copy(const Plane &plane,void *dest,size_t bytes) {
    if(bytes>plane->rgb->GetDesc().Width)throw std::runtime_error("Invalid Direct3D download");
    state.copies.push_back({plane,dest,bytes});
}

void DirectBatch::dispatch(const void *code,size_t size,const void *params,size_t bytes,int count,
                           std::initializer_list<Plane> inputs,std::initializer_list<Plane> outputs) {
    auto &d=backend();
    auto &shader=d.kernels[code];
    if(!shader)shader=d.makePipeline(code,size);
    auto *cmd=d.commands.Get();
    cmd->SetPipelineState(shader.Get());
    const size_t offset=state.params.size();
    if(offset+bytes>d.constants.capacity || inputs.size()>4 || outputs.size()>3 || count<=0)
        throw std::runtime_error("Invalid Direct3D pass");
    state.params.resize(offset+((bytes+255)&~size_t(255)));
    std::memcpy(state.params.data()+offset,params,bytes);
    cmd->SetComputeRootShaderResourceView(0,d.constants.data->GetGPUVirtualAddress()+offset);
    UINT i=1;
    for(const auto &plane:inputs) {
        state.planes.push_back(plane);
        auto *input=plane?plane->rgb.Get():d.zero.data.Get();
        cmd->SetComputeRootShaderResourceView(i==4?8:i,input->GetGPUVirtualAddress());
        ++i;
    }
    i=4;
    for(const auto &plane:outputs) {
        d.transition(plane->rgb.Get(),D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        cmd->SetComputeRootUnorderedAccessView(i++,plane->rgb->GetGPUVirtualAddress());
    }
    cmd->SetComputeRootUnorderedAccessView(7,d.result.data->GetGPUVirtualAddress());
    cmd->Dispatch(std::min(256,(count+255)/256),(count+65535)/65536,1);
    for(const auto &plane:outputs)
        d.transition(plane->rgb.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
}

bool DirectBatch::run(const std::function<void(DirectBatch &)> &build,unsigned *counter) {
    auto &d=backend();
    return d.run([&]{
        constexpr size_t stats=2*sizeof(unsigned);
        constexpr size_t capacity=65536;
        if(!d.constants.data)d.constants={d.create(capacity,D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ),capacity};
        Pipeline empty;
        d.begin(empty,stats,stats);
        State state;
        DirectBatch batch(state);
        build(batch);
        // A before/after Publish comparison can request a copy alone.
        if(!state.params.empty())d.constants.put(state.params.data(),state.params.size());
        size_t bytes=stats;
        for(const auto &c:state.copies)bytes+=c.bytes;
        if(d.read.capacity<bytes)
            d.read={d.create(bytes,D3D12_HEAP_TYPE_READBACK,D3D12_RESOURCE_STATE_COPY_DEST),bytes};
        size_t offset=stats;
        for(const auto &c:state.copies) {
            auto *resource=c.plane->rgb.Get();
            d.transition(resource,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
            d.commands->CopyBufferRegion(d.read.data.Get(),offset,resource,0,c.bytes);
            d.transition(resource,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            offset+=c.bytes;
        }
        d.submit(stats);
        Readback mapped(d.read,bytes);
        auto *status=static_cast<const unsigned *>(mapped.data);
        if(status[0])return false;
        if(counter)*counter=status[1];
        auto *src=static_cast<const uchar *>(mapped.data)+stats;
        for(const auto &c:state.copies) {
            std::memcpy(c.dest,src,c.bytes);
            src+=c.bytes;
        }
        return true;
    });
}

bool classifyDirect(std::shared_ptr<SensorSource> &source,RawPhoto &raw) {
    const int w=raw.sensorSize.width(),h=raw.sensorSize.height();
    const size_t count=size_t(w)*h;
    if(w<=0 || h<=0 || count!=raw.flags.size() || count>size_t(INT_MAX)/(raw.linear?3:1) ||
       raw.pixels.size()!=count*(raw.linear?3:1) || !QRect(0,0,w,h).contains(raw.crop))return false;
    struct Params {
        int count,width,rgb,left,top,right,bottom;
        std::array<int,4> black,limit,channel;
    };
    static_assert(sizeof(Params)==76);
    const Params p{int(count),w,raw.linear,raw.crop.left(),raw.crop.top(),raw.crop.right(),raw.crop.bottom(),
                   raw.black,raw.flagLevels(),raw.channels};
    auto planes=std::make_shared<SensorSource>();
    unsigned stats[2]{};
    if(!DirectBatch::run([&](DirectBatch &batch) {
        auto pixels=batch.upload(raw.pixels.data(),raw.pixels.size()*sizeof(quint16));
        const int words=int((count+3)/4);
        auto flags=batch.blank(words*sizeof(unsigned)),totals=batch.zeros(2);
        batch.pass(classifySitesDxil,p,words,{pixels},{flags,totals});
        batch.copy(flags,raw.flags.data(),count);
        batch.copy(totals,stats,sizeof(stats));
        planes->pixels=pixels->rgb;
        planes->flags=flags->rgb;
    }))return false;
    source=std::move(planes);
    raw.clipped=int(stats[0]);
    raw.underBlack=int(stats[1]);
    if(qEnvironmentVariableIsSet("ORIGIN_PREVIEW_TRACE"))
        qInfo()<<"Direct3D 12 sites"<<raw.sensorSize<<"clipped"<<raw.clipped<<"under black"<<raw.underBlack;
    return true;
}

std::shared_ptr<DirectImage> sampleDirect(std::shared_ptr<SensorSource> &source,const RawPhoto &raw,
        QSize raster,QRect area,Recovery recovery,Vec wb,QImage &mask,const GeometryMap *mapping,
        std::span<ScenePixel> mirror,bool overlay) {
    SensorParams p{};
    const auto count=size_t(area.width())*area.height();
    if(count>directPixelLimit || (!mirror.empty() && mirror.size()!=count) ||
       !sensorParams(p,raw,raster,area,recovery,wb,mapping) ||
       p.w>65535*16 || p.h>65535*8)return {};
    std::shared_ptr<DirectImage> output;
    backend().run([&]{
        output=backend().reconstruct(source,raw,p,mask,mirror,overlay);
        return bool(output);
    });
    return output;
}

std::shared_ptr<DirectImage> cameraDirect(std::shared_ptr<DirectImage> &sensor,
        std::span<ScenePixel> pixels,const std::shared_ptr<const Anchor> &anchor,
        Vec multiplier,Matrix tint,double &fraction,std::span<unsigned> extensionMask,bool xyz,int first,int length) {
    const auto bytes=sensor?sensor->rgb->GetDesc().Width:pixels.size_bytes();
    const auto n=bytes/sizeof(ScenePixel);
    if(!n || n>directPixelLimit || n*sizeof(ScenePixel)!=bytes ||
       (!pixels.empty() && pixels.size()!=n) || (anchor && anchor->cube.size()!=33*33*33*3) ||
       first<0 || size_t(first)>=n || length<0 || size_t(length)>n-first ||
       (!extensionMask.empty() && extensionMask.size()!=(n+31)/32))return {};
    std::shared_ptr<DirectImage> output;
    backend().run([&]{
        output=backend().convert(sensor,pixels,anchor,multiplier,tint,fraction,extensionMask,xyz,first,length,n);
        return bool(output);
    });
    return output;
}

bool renderDirect(std::shared_ptr<DirectImage> &cache,const PreviewPass &pass,QImage &image,QPoint dest,
                  std::vector<int> &recheck) {
    if(pass.target<0 || pass.target>1 || pass.area.isEmpty() || pass.input.empty() ||
       pass.input.size()>directPixelLimit || pass.stride<=0 ||
       (cache && cache->rgb->GetDesc().Width!=pass.input.size_bytes()) ||
       !QRect(0,0,pass.stride,int(pass.input.size()/pass.stride)).contains(pass.area) ||
       !image.rect().contains(QRect(dest,pass.area.size())) ||
       (pass.monitor!=SkinView::Off && (!pass.skin || pass.skin->size()!=image.size())) ||
       (!pass.gains.empty() && pass.gains.size()!=pass.input.size()) ||
       (pass.overview && (pass.sx<=0 || pass.sy<=0)))return false;
    return backend().run([&]{return backend().render(cache,pass,image,dest,recheck);});
}
} // namespace origin
