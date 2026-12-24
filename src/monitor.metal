// The master and scopes never see this monitoring transform. Texture values
// are linear P3 relative to reference white. Both zoom levels use one shoulder.
struct MonitorParams {
    float4 fit,tile;
    float2 size;
    float headroom;
    int grid;
};
kernel void presentHDR(texture2d<float,access::sample> fit [[texture(0)]],
                       texture2d<float,access::sample> detail [[texture(1)]],
                       texture2d<half,access::write> out [[texture(2)]],
                       constant MonitorParams &p [[buffer(0)]],
                       uint2 xy [[thread_position_in_grid]]) {
    if(xy.x>=out.get_width() || xy.y>=out.get_height())return;
    float2 pos=(float2(xy)+.5f)*p.size/float2(out.get_width(),out.get_height());
    float2 uv=(pos-p.fit.xy)/p.fit.zw;
    constexpr sampler smooth(coord::normalized,address::clamp_to_edge,filter::linear);
    constexpr sampler point(coord::normalized,address::clamp_to_edge,filter::nearest);
    float3 light=fit.sample(smooth,uv).rgb;
    if(p.tile.z>0) {
        float2 t=(pos-p.tile.xy)/p.tile.zw;
        if(all(t>=0.f) && all(t<1.f))
            light=p.tile.z>=2.f*detail.get_width()?detail.sample(point,t).rgb:detail.sample(smooth,t).rgb;
    }
    light=hdr::monitor(light,p.headroom);
    if(p.grid) {
        float2 d=min(abs(uv-1.f/3),abs(uv-2.f/3))*p.fit.zw;
        if(min(d.x,d.y)<.5f)light=mix(light,float3(1),.51f);
    }
    out.write(half4(half3(light),1.h),xy);
}
