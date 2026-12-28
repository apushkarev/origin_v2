// Camera profiling from measured RGB sensitivities and a scene SPD.
// Solve the NN-B matrix, then fit the remaining D50 error in normalized JzAzBz.
#include "profiling.h"
#ifdef ORIGIN_D3D12
#include "direct_compute.h"
#include "fitCube_dxil.h"
#endif
#include <algorithm>
#include <cmath>
#include <future>
#include <limits>
#include <list>
#include <mutex>
#include <numeric>
#include <optional>
#include <thread>
#if defined(__aarch64__)
#include <arm_neon.h>
#endif
#ifdef __APPLE__
#define ACCELERATE_NEW_LAPACK
#include <Accelerate/Accelerate.h>
#include <dispatch/dispatch.h>
#else
#include <cblas.h>
#ifdef _WIN32
static_assert(sizeof(blasint)==sizeof(int),"Use the LP64 build of OpenBLAS");
#endif
// LP64 Fortran LAPACK entry points, as selected by CMake.
extern "C" {
void dgelss_(const int*,const int*,const int*,double*,const int*,double*,const int*,double*,const double*,int*,double*,const int*,int*);
void dgeqp3_(const int*,const int*,double*,const int*,int*,double*,double*,const int*,int*);
void dgesv_(const int*,const int*,double*,const int*,int*,double*,const int*,int*);
void dposv_(const char*,const int*,const int*,double*,const int*,double*,const int*,int*);
}
#endif

namespace origin {
namespace {
using namespace profiling;
using std::vector;
using std::array;
constexpr int D=N+4, G=33, Nodes=G*G*G, Channels=3;
constexpr double ridge=.0001, radius=.35;
using Features=array<double,19>;
void require(bool ok,const char *msg) {
    if(!ok)fail(QStringLiteral("Camera profiling · ")+QString::fromUtf8(msg));
}
const Surfaces &surfaces() {
    static const Surfaces data;
    return data;
}
// A separate pool from Qt's render workers avoids nested pool starvation.
// Return worker exceptions to the submitting thread before rethrowing.
template<class F> void partition(int n,F fn) {
    const int jobs=std::clamp(int(std::thread::hardware_concurrency()),1,std::min(10,n));
    if(jobs==1) {fn(0,n);return;}
#ifdef __APPLE__
    vector<std::exception_ptr> errors(jobs);
    auto *error=errors.data();
    dispatch_apply(jobs,dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^(size_t i){
        try {fn(int(i)*n/jobs,int(i+1)*n/jobs);}
        catch(...) {error[i]=std::current_exception();}
    });
    for(auto &e:errors)if(e)std::rethrow_exception(e);
#else
    vector<std::future<void>> results;
    for(int i=1;i<jobs;++i)results.push_back(std::async(std::launch::async,fn,i*n/jobs,(i+1)*n/jobs));
    fn(0,n/jobs);
    for(auto &task:results)task.get();
#endif
}

struct Response {
    Sensor kernel;
    Vec gains;
    Vec integrate(const Surfaces &data,int i) const {
        Vec v;
        for(int j=0;j<Bands;++j)v=v+kernel[j]*data.spectra[i][j];
        return v;
    }
    Response(const Surfaces &data,const Sensor &sensor,const Illuminant &light) {
        for(int i=0;i<Bands;++i)kernel[i]=sensor[i]*light.power[i];
        Vec neutral;
        for(int i:data.neutrals)neutral=neutral+integrate(data,i)*(1./(data.xyz[i].y*84.97));
        require(std::min({neutral.x,neutral.y,neutral.z})>0,"Light has insufficient sensor overlap");
        gains={neutral.y/neutral.x,1.,neutral.y/neutral.z};
        Vec m13=integrate(data,data.white)*gains;
        double white=(m13.x+m13.y+m13.z)/3.;
        require(white>0 && std::isfinite(white),"Invalid M13 response");
        auto scale=gains*(1./white);
        for(auto &k:kernel)k=k*scale;
    }
};

struct Bounds {
    Vec lo{1e8,1e8,1e8},hi{-1e8,-1e8,-1e8};
    void add(Vec v) {
        for(int k=0;k<3;k++){lo[k]=std::min(lo[k],v[k]);hi[k]=std::max(hi[k],v[k]);}
    }
    Bounds expanded() const {
        Bounds out;
        for (int k=0;k<3;k++) {
            out.lo[k]=k?std::nearbyint(lo[k]*(lo[k]<0?1.25:.8)*1e5)/1e5:0.;
            out.hi[k]=std::nearbyint(hi[k]*(hi[k]>0?1.25:.8)*1e5)/1e5;
            require(out.hi[k]>out.lo[k],"Invalid Jz bounds");
        }
        return out;
    }
};
struct Prep {
    Anchor lamp;
    Bounds range;
    vector<Vec> source=vector<Vec>(N);
};
Features features(Vec v) {
    const auto [r,g,b]=v;
    return {r,g,b,r*(r-g),r*(r-b),g*(g-b),g*(g-r),b*(b-r),r*r*(r-g),r*r*(r-b),
        g*g*(g-r),g*g*(g-b),b*b*(b-r),b*b*(b-g),r*g*(r-b),r*b*(r-g),g*b*(g-r),
        std::log((r+.005)/(g+.005)),std::log((r+.005)/(b+.005))};
}
// The NN-B design has a linear dependence. Solve the minimum-norm problem by SVD.
array<Features,3> leastSquares(const vector<Features>& basis,const array<Vec,N>& target,int cols) {
    const Vec white{.9642,1.,.8249};
    const int m=N,n=cols-1,lwork=8192;
    vector<double> a(m*n),b(3*m),work(lwork),s(n);
    for (int i=0;i<m;i++) {
        for (int j=0;j<n;j++) a[m*j+i]=basis[i][j+1]-(j<2?basis[i][0]:0.);
        for (int k=0;k<3;k++) b[m*k+i]=target[i][k]-white[k]*basis[i][0];
    }
    const double rcond=m*std::numeric_limits<double>::epsilon();
    int rank,info;
    dgelss_(&m,&n,&Channels,a.data(),&m,b.data(),&m,s.data(),&rcond,&rank,work.data(),&lwork,&info);
    require(!info && rank>=(cols==19?17:2),"Failed SVD");
    array<Features,3> result{};
    for(int i=0;i<3;i++) {
        std::copy_n(b.data()+i*m,n,result[i].data()+1);
        result[i][0]=white[i]-result[i][1]-result[i][2];
    }
    return result;
}


Prep prepare(const Surfaces &data,const Sensor &s,const Illuminant &l) {
    Prep p; auto &a=p.lamp;
    a.id=l.id;
    a.to65=data.to65;a.to50=data.to50;a.toAP1=data.toAP1;
    Response response(data,s,l);
    a.wb=response.gains;
    vector<Features> design(N);
    for(int i=0;i<N;i++) {
        auto rgb=response.integrate(data,i);
        require(std::min({rgb.x,rgb.y,rgb.z})>=0 && std::isfinite(rgb.x+rgb.y+rgb.z),"Invalid camera response");
        design[i]=features(rgb);
    }
    a.coefficients=leastSquares(design,data.xyz,19);
    auto linear=leastSquares(design,data.xyz,3);
    auto row=[&](int i){return Vec{linear[i][0],linear[i][1],linear[i][2]};};
    a.linear={row(0),row(1),row(2)};
    for(int i=0;i<N;i++) {
        Vec predicted;
        for(int k=0;k<3;k++) {
            double x=std::inner_product(design[i].begin(),design[i].end(),a.coefficients[k].begin(),0.);
            predicted[k]=std::max(1./84.97,x);
        }
        p.source[i]=jz::encode(data.to65*predicted);
        auto v=p.source[i];
        require(std::isfinite(v.x+v.y+v.z),"Invalid predicted color");
        p.range.add(p.source[i]);p.range.add(data.jab[i]);
    }
    return p;
}

// Use a common domain for every Planckian temperature. Only prepare the
// fourteen small design matrices once, without building fourteen LUTs.
Bounds planckRange(const Surfaces &data,const Sensor &s) {
    vector<const Illuminant*> lamps;
    for(const auto &l:standardLights())if(planckTemperature(l.id))lamps.push_back(&l);
    require(!lamps.empty(),"Missing Planckian references");
    vector<Bounds> raw(lamps.size());
    partition(int(raw.size()),[&](int start,int end){
        for(int i=start;i<end;i++)raw[i]=prepare(data,s,*lamps[i]).range;
    });
    Bounds all;
    for(auto &b:raw){all.add(b.lo);all.add(b.hi);}
    return all.expanded();
}

struct Spline {
    alignas(64) double x[3][N],w[3][D]{};
    std::unique_ptr<double[]> matrix{new double[D*D]};
    void build(Prep& p,const Surfaces& data,Bounds bounds) {
        auto& a=p.lamp;
        a.low=bounds.lo;a.span=bounds.hi-bounds.lo;
        for(int k=0;k<3;k++)for(int i=0;i<N;i++) {
            auto norm=[&](Vec v){return std::clamp((v[k]-a.low[k])/a.span[k],0.,1.);};
            x[k][i]=norm(p.source[i]);
            w[k][i]=norm(data.jab[i])-x[k][i];
        }
        // Column-major matrix [K+lambda I, P ; transpose(P), 0].
        partition(N,[&](int first,int last){
            for(int j=first;j<last;j++) {
                double *col=matrix.get()+D*j;
#if defined(__aarch64__)
                static_assert(N%2==0);
                for(int i=0;i<N;i+=2) {
                    auto dx=vsubq_f64(vld1q_f64(x[0]+i),vdupq_n_f64(x[0][j]));
                    auto dy=vsubq_f64(vld1q_f64(x[1]+i),vdupq_n_f64(x[1][j]));
                    auto dz=vsubq_f64(vld1q_f64(x[2]+i),vdupq_n_f64(x[2][j]));
                    auto r2=vfmaq_f64(vfmaq_f64(dx*dx,dy,dy),dz,dz);
                    vst1q_f64(col+i,r2*vsqrtq_f64(r2));
                }
#else
                for(int i=0;i<N;i++) {
                    double dx=x[0][i]-x[0][j],dy=x[1][i]-x[1][j],dz=x[2][i]-x[2][j];
                    double r2=dx*dx+dy*dy+dz*dz;
                    col[i]=r2*std::sqrt(r2);
                }
#endif
                col[j]=ridge;
                for(int k=0;k<4;k++)col[N+k]=matrix[D*(N+k)+j]=k?x[k-1][j]:1.;
            }
        });
        for(int j=N;j<D;j++)std::fill_n(matrix.get()+D*j+N,4,0.);
    }
    void solve() {
        // Pick four independent affine rows using column pivoting of transpose(P).
        // Apply the same swaps to centers, kernel, and targets.
        constexpr int F=4,M=N-F,Work=8192;
        double *H=matrix.get();
        double pt[F*N],tau[F],work[Work];
        int info,order[N]={};
        for(int i=0;i<N;i++)std::copy_n(H+D*i+N,F,pt+F*i);
        dgeqp3_(&F,&N,pt,&F,order,tau,work,&Work,&info);
        require(!info,"Pivoting failed");
        for(int i=0;i<F;i++) {
            int j=order[i]-1;
            if(j==i)continue;
            for(int k=i+1;k<F;k++) if(order[k]==i+1)order[k]=j+1;
            for(int k=0;k<3;k++) {
                std::swap(x[k][i],x[k][j]);
                std::swap(w[k][i],w[k][j]);
            }
            std::swap_ranges(H+D*i,H+D*(i+1),H+D*j);
            for(int k=0;k<D;k++)std::swap(H[k*D+i],H[k*D+j]);
        }
        // B=P_tail inv(P_top). Columns in Z=[-B^T; I] span null(transpose(P)).
        // Z^T (K + ridge I) Z is positive definite for the cubic kernel.
        double inv[F*F]={},P[F*F],B[F*M],C[F*M];
        for(int i=0;i<F;i++){
            inv[i*F+i]=1.;
            std::copy_n(H+D*(N+i),F,P+F*i);
        }
        int piv[F];
        dgesv_(&F,&F,P,&F,piv,inv,&F,&info);
        require(!info,"Degenerate affine term");
        cblas_dgemm(CblasColMajor,CblasNoTrans,CblasNoTrans,M,F,F,1.,
                    H+D*N+F,D,inv,F,0.,B,M);
        for(int j=0;j<F;j++)std::copy_n(H+j*D+F,M,C+j*M);
        cblas_dgemm(CblasColMajor,CblasNoTrans,CblasNoTrans,M,F,F,-.5,B,M,H,D,1.,C,M);
        // Update only the lower triangle and leave the first four rows intact.
        cblas_dsyr2k(CblasColMajor,CblasLower,CblasNoTrans,M,F,-1.,B,M,C,M,1.,H+F*D+F,D);
        double rhs[3*M];
        for(int k=0;k<3;k++)std::copy_n(w[k]+F,M,rhs+k*M);
        cblas_dgemm(CblasColMajor,CblasNoTrans,CblasNoTrans,M,Channels,F,-1.,B,M,&w[0][0],D,1.,rhs,M);
        dposv_("L",&M,&Channels,H+F*D+F,&D,rhs,&M,&info);
        require(!info,"Projected Cholesky solve failed");
        double top[3*F];
        for(int k=0;k<3;k++){
            std::copy_n(w[k],F,top+F*k);
            std::copy_n(rhs+k*M,M,w[k]+F);
        }
        cblas_dgemm(CblasColMajor,CblasTrans,CblasNoTrans,F,Channels,M,-1.,B,M,rhs,M,0.,&w[0][0],D);
        // Recover the affine polynomial using the four original kernel equations.
        cblas_dgemm(CblasColMajor,CblasNoTrans,CblasNoTrans,F,Channels,N,-1.,H,D,&w[0][0],D,1.,top,F);
        for(int k=0;k<3;k++)for(int i=0;i<F;i++)
            for(int j=0;j<F;j++)w[k][N+i]+=inv[j*F+i]*top[k*F+j];
    }
#ifdef ORIGIN_D3D12
    bool direct(float *out) const {
        if(qEnvironmentVariableIsSet("ORIGIN_FIT_CPU") || qEnvironmentVariableIsSet("ORIGIN_PREVIEW_CPU")
           || qEnvironmentVariableIsSet("ORIGIN_PROFILE_CPU") || !directDoublePrecision())return false;
        struct Params {int centers,grid;double spacing,radius,inverse;};
        static_assert(sizeof(Params)==32);
        const Params p{N,G,1./(G-1),radius,1./radius};
        return DirectBatch::run([&](DirectBatch &batch) {
            auto sites=batch.upload(x,sizeof(x)),weights=batch.upload(w,sizeof(w));
            const size_t bytes=3*Nodes*sizeof(float);
            auto cube=batch.blank(bytes);
            batch.pass(fitCubeDxil,p,Nodes,{sites,weights},{cube});
            batch.copy(cube,out,bytes);
        });
    }
#endif
    // Compute the radial kernel once per site and accumulate all three outputs in double.
    void cpu(float *out) const {
        partition(Nodes,[&](int first,int last){
            for(int j=first;j<last;j++) {
                double q[3]={double(j/(G*G))/(G-1),double(j/G%G)/(G-1),double(j%G)/(G-1)};
#if defined(__aarch64__)
                auto qx=vdupq_n_f64(q[0]),qy=vdupq_n_f64(q[1]),qz=vdupq_n_f64(q[2]);
                auto u=vdupq_n_f64(0.),v=u,t=u,nearest=vdupq_n_f64(4.);
                for(int i=0;i<N;i+=2) {
                    auto dx=vld1q_f64(x[0]+i)-qx,dy=vld1q_f64(x[1]+i)-qy,dz=vld1q_f64(x[2]+i)-qz;
                    auto r2=vfmaq_f64(vfmaq_f64(dx*dx,dy,dy),dz,dz);
                    nearest=vminq_f64(nearest,r2);
                    auto phi=r2*vsqrtq_f64(r2);
                    u=vfmaq_f64(u,phi,vld1q_f64(w[0]+i));
                    v=vfmaq_f64(v,phi,vld1q_f64(w[1]+i));
                    t=vfmaq_f64(t,phi,vld1q_f64(w[2]+i));
                }
                double minimum=vminvq_f64(nearest);
                double sums[3]={vaddvq_f64(u),vaddvq_f64(v),vaddvq_f64(t)};
#else
                double minimum=4.,sums[3]={};
                for(int i=0;i<N;i++) {
                    double dx=x[0][i]-q[0],dy=x[1][i]-q[1],dz=x[2][i]-q[2];
                    double r2=dx*dx+dy*dy+dz*dz;
                    minimum=std::min(minimum,r2);
                    double phi=r2*std::sqrt(r2);
                    for(int k=0;k<3;++k)sums[k]+=w[k][i]*phi;
                }
#endif
                double d=std::max(0.,std::sqrt(minimum)-radius)/radius;
                double damp=d>0?std::exp(-d*d):1.;
                for(int k=0;k<3;k++){
                    const auto* b=w[k]+N;
                    double z=q[k]+damp*(b[0]+q[0]*b[1]+q[1]*b[2]+q[2]*b[3]+sums[k]);
                    out[3*j+k]=float(std::clamp(z,0.,1.));
                }
            }
        });
    }
};
} // namespace

// Each immutable measurement revision owns one small LRU. Serialize misses
// for that sensor so concurrent exports share one solve and its scratch space.
// Renderers retain shared ownership of their LUT across eviction.
struct CameraFit {
    explicit CameraFit(const profiling::Sensor &s):sensor(s) {}
    const profiling::Sensor sensor;
    std::mutex lock;
    std::optional<Bounds> planck;
    std::list<std::shared_ptr<const Anchor>> recent;

    std::shared_ptr<const Anchor> resolve(const Illuminant &light) {
        std::lock_guard guard(lock);
        for(auto it=recent.begin();it!=recent.end();++it)if((*it)->id==light.id) {
            recent.splice(recent.begin(),recent,it);
            return recent.front();
        }
        const auto &data=surfaces();
        auto p=prepare(data,sensor,light);
        auto bounds=p.range.expanded();
        if(planckTemperature(light.id)) {
            if(!planck)planck=planckRange(data,sensor);
            bounds=*planck;
        }
        auto spline=std::make_unique<Spline>();
        spline->build(p,data,bounds);
        spline->solve();
        p.lamp.cube.resize(3*Nodes);
#ifdef ORIGIN_D3D12
        p.lamp.direct3dFit=spline->direct(p.lamp.cube.data());
#endif
        if(!p.lamp.direct3dFit)spline->cpu(p.lamp.cube.data());
        for(auto v:p.lamp.cube)require(v>=0 && v<=1,"Invalid spline output");
        recent.push_front(std::make_shared<const Anchor>(std::move(p.lamp)));
        if(recent.size()>12)recent.pop_back();
        return recent.front();
    }
};
std::shared_ptr<CameraFit> profiling::makeFit(const Sensor &sensor) {
    return std::make_shared<CameraFit>(sensor);
}
Vec Profile::whiteBalance(const QString &id) const {
    if(!fit)fail("White balance requires camera measurements.");
    return Response(surfaces(),fit->sensor,light(id)).gains;
}
std::shared_ptr<const Anchor> Profile::resolve(const QString &id) const {
    if(!fit)fail("Missing sensor measurements.");
    return fit->resolve(light(id));
}
} // namespace origin
