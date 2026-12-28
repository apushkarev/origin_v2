// Evaluate the solved cubic polyharmonic spline at all grid nodes. Large
// terms cancel, so keep distances, coefficients and running sums in FP64.
struct FitParams {int centers,grid;double spacing,radius,inverse;};
StructuredBuffer<FitParams> params : register(t0);
StructuredBuffer<double> sites : register(t1);
StructuredBuffer<double> weights : register(t2);
RWStructuredBuffer<float3> cube : register(u0);

double distanceRoot(double r2) {
    // SM 6.0 has no native double sqrt. Two Newton refinements recover
    // double precision from a hardware reciprocal square root estimate.
    if(r2<1.e-30L)return 0.L;
    double inv=double(rsqrt(float(r2)));
    [unroll] for(int i=0;i<2;i++)inv*=1.5L-(.5L*r2)*inv*inv;
    return r2*inv;
}

double attenuation(double distance,FitParams p) {
    if(distance<=p.radius)return 1.L;
    double d=(distance-p.radius)*p.inverse;
    // exp(-d*d) with a reduced argument in [-.0625,0] for a unit cube
    // and radius .35. Squaring restores the exponent after the series.
    double t=-d*d/256.L;
    double a=1.L;
    [unroll] for(int j=10;j>=1;j--)a=1.L+a*t*(1.L/double(j));
    [unroll] for(int k=0;k<8;k++)a*=a;
    return a;
}

[numthreads(256,1,1)]
void fitCube(uint3 id:SV_DispatchThreadID) {
    int j=int(id.x+65536*id.y);
    FitParams p=params[0];
    int g=p.grid,n=p.centers,stride=n+4;
    if(j>=g*g*g)return;
    double3 q=double3(j/(g*g),j/g%g,j%g)*p.spacing;
    double3 sums=0.L;
    double nearest=4.L;
    [loop] for(int i=0;i<n;i++) {
        double3 v=double3(sites[i],sites[i+n],sites[i+2*n])-q;
        double r2=v.x*v.x+v.y*v.y+v.z*v.z;
        nearest=min(nearest,r2);
        double phi=r2*distanceRoot(r2);
        sums+=phi*double3(weights[i],weights[i+stride],weights[i+2*stride]);
    }
    double damp=attenuation(distanceRoot(nearest),p);
    double3 value;
    [unroll] for(int c=0;c<3;c++) {
        int b=c*stride+n;
        double affine=weights[b]+q.x*weights[b+1]+q.y*weights[b+2]+q.z*weights[b+3];
        value[c]=q[c]+damp*(affine+sums[c]);
    }
    cube[j]=saturate(float3(value));
}
