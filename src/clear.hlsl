// Explicitly clear counters before a dispatch that accumulates into them.
StructuredBuffer<uint> words : register(t0);
RWStructuredBuffer<uint> counters : register(u0);
[numthreads(256,1,1)]
void clearWords(uint3 id : SV_DispatchThreadID) {
    uint i=id.x+65536*id.y;
    if(i<words[0])counters[i]=0;
}
