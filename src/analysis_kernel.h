// Appended to preview_kernel.h so the fixed Auto Curves grid uses the
// same scene and display transform as the visible image.
kernel void rankCodes(constant AnalysisParams &a [[buffer(0)]],
                      device const packed_float3 *rgb [[buffer(1)]],
                      device const float *gains [[buffer(2)]],
                      device const PreviewSegment *segments [[buffer(3)]],
                      device ushort4 *codes [[buffer(4)]],device atomic_uint *bins [[buffer(5)]],
                      device atomic_uint *invalid [[buffer(6)]],uint i [[thread_position_in_grid]]) {
    constant const PreviewUniforms &p=a.grade;
    if(i>=uint(p.width*p.height))return;
    float3 v;
    float3 code=beforeDisplay(float3(rgb[i]),p.hasGains?gains[i]:1.f,p,segments,v);
    if(!all(isfinite(code)) || !all(isfinite(v))) {
        atomic_store_explicit(invalid,1u,memory_order_relaxed);
        code=0;
    }
    code=displayCurves(code,p,segments);
    if(a.channels==1) {
        float3 weights=p.target==hdr::Target?float3(.2627f,.678f,.0593f):p.target?float3(.22897f,.69174f,.07929f):float3(.2126f,.7152f,.0722f);
        code.x=dot(code,weights);
    }
    ushort3 q=ushort3(floor(saturate(code)*4095.f+.5f));
    codes[i]=ushort4(q,0);
    for(int c=0;c<a.channels;++c)
        atomic_fetch_add_explicit(bins+((i%8)*a.channels+c)*4096+q[c],1u,memory_order_relaxed);
}
kernel void sumCodes(constant AnalysisParams &a [[buffer(0)]],device const uint *shards [[buffer(1)]],
                     device uint *bins [[buffer(2)]],uint i [[thread_position_in_grid]]) {
    if(i>=uint(a.channels*4096))return;
    uint sum=0;
    for(int k=0;k<8;k++)sum+=shards[k*a.channels*4096+i];
    bins[i]=sum;
}
// A few extra bins around each percentile let the CPU reproduce the exact
// tie handling and original 32-bit display samples in the selected tails.
kernel void cutoffs(constant AnalysisParams &a [[buffer(0)]],device const uint *bins [[buffer(1)]],
                    device int *limits [[buffer(2)]],uint i [[thread_position_in_grid]]) {
    if(i>=uint(2*a.channels))return;
    int left=a.grade.width*a.grade.height/1000;
    for(int k=0;k<4096;k++) {
        int index=(i&1)?4095-k:k;
        left-=int(bins[(i/2)*4096+index]);
        if(left<0) {limits[i]=index+((i&1)?-4:4);return;}
    }
}
kernel void candidates(constant AnalysisParams &a [[buffer(0)]],device const ushort4 *codes [[buffer(1)]],
                       device const int *limits [[buffer(2)]],device uint *selected [[buffer(3)]],
                       uint word [[thread_position_in_grid]]) {
    uint total=a.grade.width*a.grade.height;
    if(word*32>=total)return;
    uint mask=0;
    for(uint k=0;k<32 && word*32+k<total;k++) {
        ushort4 q=codes[word*32+k];
        for(int c=0;c<a.channels;c++)if(q[c]<=limits[2*c] || q[c]>=limits[2*c+1])mask|=1u<<k;
    }
    selected[word]=mask;
}
