// Each thread owns four consecutive sites, including any short final word.
// Keep the packed flag layout used by the reconstruction shader.
struct SiteParams {
    int count,width,rgb,left,top,right,bottom;
    int4 black,limit,channel;
};
StructuredBuffer<SiteParams> params : register(t0);
ByteAddressBuffer samples : register(t1);
RWStructuredBuffer<uint> flags : register(u0);
RWStructuredBuffer<uint> counts : register(u1);

int sampleCode(int i) {
    return int((samples.Load((i>>1)*4)>>(16*(i&1)))&65535u);
}

[numthreads(256,1,1)]
void classifySites(uint3 id:SV_DispatchThreadID) {
    int word=int(id.x+65536*id.y);
    SiteParams p=params[0];
    if(4*word>=p.count)return;
    uint bits=0,clipped=0,under=0;
    for(int j=0;j<4 && word*4+j<p.count;j++) {
        int i=word*4+j,x=i%p.width,y=i/p.width;
        uint mask=0;
        if(p.rgb) {
            bool inside=x>=p.left && y>=p.top && x<=p.right && y<=p.bottom;
            [unroll] for(int c=0;c<3;c++) {
                int v=sampleCode(3*i+c);
                if(v>=p.limit[c])mask|=1u<<c;
                if(inside && v<p.black[c])under++;
            }
            if(inside && mask)clipped++;
        } else {
            int k=((y&1)<<1)+(x&1);
            int v=sampleCode(i);
            if(v>=p.limit[k])mask=1u<<p.channel[k];
            if(v<p.black[k])under++;
            if(mask)clipped++;
        }
        bits|=mask<<(8*j);
    }
    flags[word]=bits;
    if(clipped)InterlockedAdd(counts[0],clipped);
    if(under)InterlockedAdd(counts[1],under);
}
