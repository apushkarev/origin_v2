// Shared scene and display math for the Windows viewport and strip exporter.
// Resources use the same layout in both entry points.
float3 sceneAt(int i,PreviewUniforms p) {
    float gain=1;
    [branch] if(p.hasGains)gain=spatial[i];
    float3 v=grade(image[i],gain,p);
    [unroll] for(int c=0;c<3;c++)if(p.count[0] || p.count[c+1]) {
        float u=stops(v[c]);
        float z=curve(curve(u,0,p,segments),c+1,p,segments);
        v[c]*=exp2((z-u)*12.f);
    }
    return matrixRGB(p.cat,v);
}

float3 displayOf(float3 v,PreviewUniforms p) {
    float3 rgb=standard(matrixRGB(p.toP3,v),p.target,p.to709,printRelease(v,p.target,p.printStrength));
    if(!all(isfinite(rgb)))InterlockedOr(status[0],1u);
    [unroll] for(int c=0;c<3;c++) {
        float code=curve(curve(rgb[c],4,p,segments),c+5,p,segments);
        rgb[c]=saturate((saturate(code)-p.black[c])*p.inverseRange[c]);
    }
    return rgb;
}
