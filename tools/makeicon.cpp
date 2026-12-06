// Renders the Dopplers GPU Mon icon procedurally -> assets/gpumon.ico (+ preview png)
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>
#include <algorithm>
using namespace std;
struct C { float r, g, b, a; };
static C over(C d, C s) { // s over d, straight alpha
    float a = s.a + d.a * (1 - s.a);
    if (a <= 0) return {0,0,0,0};
    return {(s.r*s.a + d.r*d.a*(1-s.a))/a, (s.g*s.a + d.g*d.a*(1-s.a))/a, (s.b*s.a + d.b*d.a*(1-s.a))/a, a};
}
static float cl(float x){ return x<0?0:x>1?1:x; }
static float sm(float e0,float e1,float x){ float t=cl((x-e0)/(e1-e0)); return t*t*(3-2*t); }
static float sdBox(float x,float y,float hx,float hy,float r){ float qx=fabsf(x)-hx+r,qy=fabsf(y)-hy+r;
    return hypotf(max(qx,0.f),max(qy,0.f))+min(max(qx,qy),0.f)-r; }
static C ramp(float t){ // green -> yellow -> red
    C g{0.18f,0.90f,0.45f,1}, y{1.0f,0.82f,0.20f,1}, r{1.0f,0.25f,0.22f,1};
    auto mix=[](C a,C b,float k){ return C{a.r+(b.r-a.r)*k,a.g+(b.g-a.g)*k,a.b+(b.b-a.b)*k,1}; };
    return t<0.5f ? mix(g,y,t*2) : mix(y,r,(t-0.5f)*2);
}
// coverage helper: 1 inside (d<0) with 1px-ish AA is handled by supersampling, so hard edge here
static C shade(float x, float y) { // x,y in -1..1, y up
    C px{0,0,0,0};
    // tile
    float dt = sdBox(x,y,0.96f,0.96f,0.30f);
    if (dt > 0) return px;
    float v = cl((1 - y) * 0.5f);
    px = {0.055f + 0.06f*v, 0.07f + 0.07f*v, 0.12f + 0.11f*v, 1};
    // tile rim
    float rim = sm(-0.045f, 0.f, dt);
    px = over(px, {0.35f,0.45f,0.65f, rim*0.55f});
    // soft glow behind chip
    float rr = hypotf(x,y);
    px = over(px, {0.1f,0.8f,0.9f, 0.20f*(1 - sm(0.f,0.62f,rr))});
    // gauge arc, 270 deg sweep, gap at the bottom
    const float PI=3.14159265f, R=0.70f, W=0.075f, fill=0.86f;
    float th = atan2f(y,x)*180/PI; if (th < -135) th += 360;
    float t = (225 - th) / 270;
    float dr = fabsf(rr - R) - W;
    auto capd = [&](float tt){ float a=(225-270*tt)*PI/180; return hypotf(x-R*cosf(a), y-R*sinf(a)) - W; };
    float d = (t>=0&&t<=1) ? dr : 1e9f;
    d = min(d, min(capd(0), capd(1)));
    if (d < 0) {
        float tc = cl(t);
        // distance to nearest cap decides colour t near the ends
        float tt = (t>=0&&t<=1) ? t : (capd(0)<capd(1) ? 0.f : 1.f);
        C col = ramp(tt);
        bool lit = tt <= fill;
        if (!lit) col = {col.r*0.22f+0.04f, col.g*0.22f+0.05f, col.b*0.22f+0.08f, 1};
        // inner highlight on lit arc
        float hl = lit ? 0.25f*(1 - sm(0.f, W, fabsf(rr-R-0.02f))) : 0.f;
        col = {min(1.f,col.r+hl), min(1.f,col.g+hl), min(1.f,col.b+hl), 1};
        px = over(px, col); (void)tc;
    }
    // tick marks on the inside of the arc
    for (int i = 0; i <= 10; i++) {
        float a = (225 - 27.0f*i) * PI/180;
        float rx = x*cosf(a)+y*sinf(a), ry = -x*sinf(a)+y*cosf(a);
        if (rx > 0.50f && rx < 0.56f && fabsf(ry) < 0.012f)
            px = over(px, {0.7f,0.78f,0.9f,0.55f});
    }
    // chip pins
    for (int s = 0; s < 4; s++) for (int k = -1; k <= 1; k++) {
        float px_ = (s<2) ? k*0.17f : (s==2 ? -0.40f : 0.40f);
        float py_ = (s<2) ? (s==0 ? 0.40f : -0.40f) : k*0.17f;
        float hx = (s<2) ? 0.034f : 0.10f, hy = (s<2) ? 0.10f : 0.034f;
        if (sdBox(x-px_, y-py_, hx, hy, 0.02f) < 0) px = over(px, {0.78f,0.85f,0.95f,1});
    }
    // chip body
    float dc = sdBox(x,y,0.33f,0.33f,0.07f);
    if (dc < 0) {
        px = over(px, {0.10f,0.13f,0.20f,1});
        px = over(px, {0.30f,0.85f,0.95f, sm(-0.035f,0.f,dc)});
        float dd = sdBox(x,y,0.19f,0.19f,0.04f);
        if (dd < 0) {
            float gv = cl((y+0.19f)/0.38f);
            px = over(px, {0.15f+0.2f*gv, 0.85f-0.35f*gv, 0.95f-0.55f*gv, 1}); // cyan->warm die
            // lightning bolt on die
            auto tri=[&](float x0,float y0,float x1,float y1,float x2,float y2){
                float d1=(x-x1)*(y0-y1)-(x0-x1)*(y-y1), d2=(x-x2)*(y1-y2)-(x1-x2)*(y-y2), d3=(x-x0)*(y2-y0)-(x2-x0)*(y-y0);
                bool n=(d1<0)||(d2<0)||(d3<0), p=(d1>0)||(d2>0)||(d3>0); return !(n&&p); };
            if (tri(0.045f,0.16f,-0.09f,-0.015f,0.02f,-0.015f) || tri(-0.045f,-0.16f,0.09f,0.015f,-0.02f,0.015f))
                px = over(px, {0.06f,0.08f,0.14f,0.95f});
        }
    }
    return px;
}
static vector<uint8_t> render(int S) { // BGRA rows top-down
    vector<uint8_t> o(S*S*4); const int N = S < 64 ? 6 : 4;
    for (int j=0;j<S;j++) for (int i=0;i<S;i++) {
        float ar=0,ag=0,ab=0,aa=0;
        for (int sy=0;sy<N;sy++) for (int sx=0;sx<N;sx++) {
            float x = ((i+(sx+0.5f)/N)/S)*2-1, y = 1-((j+(sy+0.5f)/N)/S)*2;
            C c = shade(x,y); ar+=c.r*c.a; ag+=c.g*c.a; ab+=c.b*c.a; aa+=c.a;
        }
        float a = aa/(N*N);
        float r = aa>0?ar/aa:0, g = aa>0?ag/aa:0, b = aa>0?ab/aa:0;
        uint8_t* p=&o[(j*S+i)*4]; p[0]=(uint8_t)(cl(b)*255+.5f); p[1]=(uint8_t)(cl(g)*255+.5f); p[2]=(uint8_t)(cl(r)*255+.5f); p[3]=(uint8_t)(cl(a)*255+.5f);
    }
    return o;
}
static void w16(FILE*f,int v){ fputc(v&255,f); fputc((v>>8)&255,f); }
static void w32(FILE*f,uint32_t v){ w16(f,v&0xffff); w16(f,v>>16); }
static uint32_t crcT[256];
static uint32_t crc(const uint8_t*d,size_t n,uint32_t c=0xffffffff){ for(size_t i=0;i<n;i++) c=crcT[(c^d[i])&255]^(c>>8); return c; }
static void be32(vector<uint8_t>&v,uint32_t x){ for(int i=3;i>=0;i--) v.push_back((x>>(8*i))&255); }
static void chunk(FILE*f,const char*t,const vector<uint8_t>&d){
    vector<uint8_t> b(t,t+4); b.insert(b.end(),d.begin(),d.end());
    vector<uint8_t> len; be32(len,(uint32_t)d.size()); fwrite(len.data(),1,4,f); fwrite(b.data(),1,b.size(),f);
    vector<uint8_t> c; be32(c,crc(b.data(),b.size())^0xffffffff); fwrite(c.data(),1,4,f); }
static void writePng(const char*path,int S,const vector<uint8_t>&bgra){
    for(uint32_t n=0;n<256;n++){ uint32_t c=n; for(int k=0;k<8;k++) c=c&1?0xedb88320^(c>>1):c>>1; crcT[n]=c; }
    vector<uint8_t> raw; for(int j=0;j<S;j++){ raw.push_back(0); for(int i=0;i<S;i++){ const uint8_t*p=&bgra[(j*S+i)*4]; raw.push_back(p[2]);raw.push_back(p[1]);raw.push_back(p[0]);raw.push_back(p[3]); } }
    vector<uint8_t> z{0x78,0x01}; size_t pos=0; uint32_t a=1,b=0;
    for(uint8_t x:raw){ a=(a+x)%65521; b=(b+a)%65521; }
    while(pos<raw.size()){ size_t n=min<size_t>(65535,raw.size()-pos); z.push_back(pos+n==raw.size()); z.push_back(n&255);z.push_back(n>>8);z.push_back(~n&255);z.push_back((~n>>8)&255); z.insert(z.end(),raw.begin()+pos,raw.begin()+pos+n); pos+=n; }
    be32(z,(b<<16)|a);
    FILE*f=fopen(path,"wb"); const uint8_t sig[8]={137,80,78,71,13,10,26,10}; fwrite(sig,1,8,f);
    vector<uint8_t> h; be32(h,S);be32(h,S); h.push_back(8);h.push_back(6);h.push_back(0);h.push_back(0);h.push_back(0);
    chunk(f,"IHDR",h); chunk(f,"IDAT",z); chunk(f,"IEND",{}); fclose(f);
}
int main(int argc,char**argv){
    const char* ico = argc>1?argv[1]:"gpumon.ico"; const char* png = argc>2?argv[2]:nullptr;
    int sizes[]={16,24,32,48,64,128,256}; const int n=7;
    vector<vector<uint8_t>> img; for(int s:sizes) img.push_back(render(s));
    if(png) writePng(png,256,img[n-1]);
    FILE*f=fopen(ico,"wb"); w16(f,0);w16(f,1);w16(f,n);
    uint32_t off=6+16*n; vector<uint32_t> szs;
    for(int k=0;k<n;k++){ int S=sizes[k]; uint32_t mask=((S+31)/32*4)*S; uint32_t sz=40+S*S*4+mask; szs.push_back(sz);
        fputc(S==256?0:S,f);fputc(S==256?0:S,f);fputc(0,f);fputc(0,f);w16(f,1);w16(f,32);w32(f,sz);w32(f,off); off+=sz; }
    for(int k=0;k<n;k++){ int S=sizes[k]; w32(f,40);w32(f,S);w32(f,S*2);w16(f,1);w16(f,32);w32(f,0);w32(f,S*S*4+((S+31)/32*4)*S);w32(f,0);w32(f,0);w32(f,0);w32(f,0);
        for(int j=S-1;j>=0;j--) fwrite(&img[k][j*S*4],1,S*4,f);
        for(uint32_t i=0;i<((S+31)/32*4)*(uint32_t)S;i++) fputc(0,f); }
    fclose(f); return 0; }
