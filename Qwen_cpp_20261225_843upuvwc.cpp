// ============================================================================
//  HARROW POINT LIGHT - a fully simulated lighthouse scene
//  PHASE 1/5 : FOUNDATION  (this file)
//    - renderer core: static GPU meshes, 5 draw calls, zero per-frame allocs
//    - camera: damped orbit / wheel zoom / right-drag pan / touch + pinch
//    - world: procedural island, lighthouse, rocks, distant islets, dusk sky
//    - baseline Gerstner water + procedural ocean ambience (mute at top-right)
//  ROADMAP (each phase ADDS, never removes):
//    PHASE 2 : OCEAN SIM   - full wave spectrum, shore foam, reflections
//    PHASE 3 : BEAM + LIGHT- rotating volumetric beam, shadows, day cycle
//    PHASE 4 : WORLD DETAIL- cottage, gulls, clouds, weather, vegetation
//    PHASE 5 : POLISH      - profiling, LOD, audio depth, final tuning
// ============================================================================
#include "raylib.h"
#include "rlgl.h"
#include "raymath.h"
#include <algorithm>
#include <vector>
#include <string>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdint>

// ---------------------------------------------------------------- utilities
static uint32_t rngState = 0x9E3779B9u;
static float rngf(){ rngState^=rngState<<13; rngState^=rngState>>17; rngState^=rngState<<5;
    return (float)(rngState>>8)/16777216.0f; }
static float hash2i(int x,int y){ uint32_t h=(uint32_t)x*374761393u+(uint32_t)y*668265263u;
    h=(h^(h>>13))*1274126177u; return (float)((h^(h>>16))>>8)/16777216.0f; }
static float hash3i(int x,int y,int z){ uint32_t h=(uint32_t)x*374761393u+(uint32_t)y*668265263u+(uint32_t)z*2246822519u;
    h=(h^(h>>13))*1274126177u; return (float)((h^(h>>16))>>8)/16777216.0f; }
static float sstep(float e0,float e1,float x){ float t=Clamp((x-e0)/(e1-e0),0.f,1.f); return t*t*(3-2*t); }
static float vnoise2(float x,float y){
    int ix=(int)floorf(x), iy=(int)floorf(y); float fx=x-ix, fy=y-iy;
    float sx=fx*fx*(3-2*fx), sy=fy*fy*(3-2*fy);
    float a=hash2i(ix,iy), b=hash2i(ix+1,iy), c=hash2i(ix,iy+1), d=hash2i(ix+1,iy+1);
    return a+(b-a)*sx+(c-a)*sy+(a-b-c+d)*sx*sy; }
static float fbm2(float x,float y){ float v=0,a=0.5f; for(int i=0;i<4;i++){ v+=a*vnoise2(x,y);
    x=x*2.03f+17.3f; y=y*2.03f+9.1f; a*=0.5f; } return v; }
static float vnoise3(float x,float y,float z){
    int ix=(int)floorf(x), iy=(int)floorf(y), iz=(int)floorf(z);
    float fx=x-ix, fy=y-iy, fz=z-iz;
    float sx=fx*fx*(3-2*fx), sy=fy*fy*(3-2*fy), sz=fz*fz*(3-2*fz);
    float c000=hash3i(ix,iy,iz),   c100=hash3i(ix+1,iy,iz),   c010=hash3i(ix,iy+1,iz),   c110=hash3i(ix+1,iy+1,iz);
    float c001=hash3i(ix,iy,iz+1), c101=hash3i(ix+1,iy,iz+1), c011=hash3i(ix,iy+1,iz+1), c111=hash3i(ix+1,iy+1,iz+1);
    float x00=c000+(c100-c000)*sx, x10=c010+(c110-c010)*sx, x01=c001+(c101-c001)*sx, x11=c011+(c111-c011)*sx;
    float y0=x00+(x10-x00)*sy, y1=x01+(x11-x01)*sy; return y0+(y1-y0)*sz; }

// island height field (shared by terrain, rocks, path)
static float islandH(float x,float z){
    float r=sqrtf(x*x+z*z);
    float base=8.8f*powf(Clamp(1.f-powf(r/27.f,2.1f),0.f,1.f),1.3f);
    float n=fbm2(x*0.09f,z*0.09f)*2.6f+fbm2(x*0.33f,z*0.33f)*0.5f;
    float h=base+(n-1.3f)*1.1f*sstep(4.f,12.f,r)*Clamp(1.2f-r/30.f,0.f,1.f);
    h=Lerp(h,8.6f,sstep(9.f,5.f,r));            // flatten the plateau
    h-=sstep(26.f,34.f,r)*4.5f;                 // underwater skirt
    return h; }

// ---------------------------------------------------------------- mesh builder
struct MB{
    std::vector<Vector3> P,N; std::vector<Color> C; std::vector<unsigned short> I;
    unsigned short v(Vector3 p,Vector3 n,Color c){ P.push_back(p);N.push_back(n);C.push_back(c);
        return (unsigned short)(P.size()-1); }
    void tri(unsigned short a,unsigned short b,unsigned short c){ I.push_back(a);I.push_back(b);I.push_back(c); }
    void quad(unsigned short a,unsigned short b,unsigned short c,unsigned short d,Vector3 ex){
        Vector3 n=Vector3CrossProduct(Vector3Subtract(P[b],P[a]),Vector3Subtract(P[c],P[a]));
        if(Vector3DotProduct(n,ex)<0){ tri(a,d,c); tri(a,c,b); } else { tri(a,b,c); tri(a,c,d); } }
    void quadP(Vector3 a,Vector3 b,Vector3 c,Vector3 d,Vector3 ex,Color col){
        Vector3 n=Vector3CrossProduct(Vector3Subtract(b,a),Vector3Subtract(c,a));
        if(Vector3Length(n)<1e-9f) return; n=Vector3Normalize(n);
        if(Vector3DotProduct(n,ex)<0){ unsigned short ia=v(a,n,col),ib=v(d,n,col),ic=v(c,n,col),id=v(b,n,col);
            tri(ia,ib,ic); tri(ia,ic,id); }
        else { unsigned short ia=v(a,n,col),ib=v(b,n,col),ic=v(c,n,col),id=v(d,n,col);
            tri(ia,ib,ic); tri(ia,ic,id); } }
    void triFlat(Vector3 a,Vector3 b,Vector3 c,Vector3 ex,Color col){
        Vector3 n=Vector3CrossProduct(Vector3Subtract(b,a),Vector3Subtract(c,a));
        if(Vector3Length(n)<1e-9f) return; n=Vector3Normalize(n);
        if(Vector3DotProduct(n,ex)<0){ Vector3 t=b;b=c;c=t; n=Vector3Scale(n,-1.f); }
        unsigned short ia=v(a,n,col),ib=v(b,n,col),ic=v(c,n,col); tri(ia,ib,ic); }
    void box(Vector3 ct,Vector3 sz,Color col){
        float x=sz.x/2,y=sz.y/2,z=sz.z/2;
        Vector3 p[8]={{ct.x-x,ct.y-y,ct.z-z},{ct.x+x,ct.y-y,ct.z-z},{ct.x+x,ct.y+y,ct.z-z},{ct.x-x,ct.y+y,ct.z-z},
                      {ct.x-x,ct.y-y,ct.z+z},{ct.x+x,ct.y-y,ct.z+z},{ct.x+x,ct.y+y,ct.z+z},{ct.x-x,ct.y+y,ct.z+z}};
        quadP(p[4],p[5],p[6],p[7],{0,0,1},col);  quadP(p[1],p[0],p[3],p[2],{0,0,-1},col);
        quadP(p[5],p[1],p[2],p[6],{1,0,0},col);  quadP(p[0],p[4],p[7],p[3],{-1,0,0},col);
        quadP(p[3],p[7],p[6],p[2],{0,1,0},col);  quadP(p[0],p[1],p[5],p[4],{0,-1,0},col); }
    Mesh upload(){
        Mesh m={0}; m.vertexCount=(int)P.size(); m.triangleCount=(int)I.size()/3;
        m.vertices=(float*)RL_MALLOC(P.size()*3*sizeof(float));
        m.normals =(float*)RL_MALLOC(N.size()*3*sizeof(float));
        m.colors  =(unsigned char*)RL_MALLOC(C.size()*4);
        m.indices =(unsigned short*)RL_MALLOC(I.size()*sizeof(unsigned short));
        for(size_t i=0;i<P.size();i++){ m.vertices[i*3]=P[i].x; m.vertices[i*3+1]=P[i].y; m.vertices[i*3+2]=P[i].z;
            m.normals[i*3]=N[i].x; m.normals[i*3+1]=N[i].y; m.normals[i*3+2]=N[i].z;
            m.colors[i*4]=C[i].r; m.colors[i*4+1]=C[i].g; m.colors[i*4+2]=C[i].b; m.colors[i*4+3]=C[i].a; }
        memcpy(m.indices,I.data(),I.size()*sizeof(unsigned short));
        UploadMesh(&m,false);                       // static VBOs, uploaded once
        RL_FREE(m.vertices); RL_FREE(m.normals); RL_FREE(m.colors); RL_FREE(m.indices);
        m.vertices=nullptr; m.normals=nullptr; m.colors=nullptr; m.indices=nullptr;
        P.clear();N.clear();C.clear();I.clear(); return m; }
};
struct LP{ float r,y; Color c; };
static void lathe(MB&mb,const std::vector<LP>&p,int seg,float yOff){
    int n=(int)p.size(); std::vector<Vector2> pn(n,{0,0});
    for(int i=0;i<n-1;i++){ float dr=p[i+1].r-p[i].r, dy=p[i+1].y-p[i].y, l=sqrtf(dr*dr+dy*dy);
        if(l<1e-6f) continue; pn[i].x+=dy/l; pn[i].y-=dr/l; pn[i+1].x+=dy/l; pn[i+1].y-=dr/l; }
    for(auto&v:pn){ float l=sqrtf(v.x*v.x+v.y*v.y); if(l<1e-6f){v={1,0};} else {v.x/=l;v.y/=l;} }
    std::vector<unsigned short> ring(n*seg);
    for(int i=0;i<n;i++) for(int j=0;j<seg;j++){
        float th=2.f*PI*j/seg, c=cosf(th), s=sinf(th);
        Vector3 pos={p[i].r*c,p[i].y+yOff,p[i].r*s};
        Vector3 nr=Vector3Normalize({pn[i].x*c,pn[i].y,pn[i].x*s});
        ring[i*seg+j]=mb.v(pos,nr,p[i].c); }
    for(int i=0;i<n-1;i++) for(int j=0;j<seg;j++){
        int j2=(j+1)%seg;
        unsigned short a=ring[i*seg+j],b=ring[i*seg+j2],c=ring[(i+1)*seg+j2],d=ring[(i+1)*seg+j];
        Vector3 ex=Vector3Add(Vector3Add(mb.N[a],mb.N[b]),Vector3Add(mb.N[c],mb.N[d]));
        mb.quad(a,b,c,d,ex); } }

// ---------------------------------------------------------------- palette
static const Color WHITE_T ={235,228,214,0}, RED_B={179, 41, 33,0}, RED_D={122, 28, 26,0};
static const Color STONE   ={115,110,102,0}, IRON ={ 33, 36, 41,0}, DECK ={ 89, 84, 77,0};
static const Color WOOD    ={ 59, 38, 26,0}, TRIM  ={217,209,194,0};
static const Color AMBER_E ={255,184, 89,255}, WIN_E={255,199,115,170};

// ---------------------------------------------------------------- world build
static Mesh buildWorld(){
    MB mb;
    // --- island heightfield ---
    const int NG=128; const float SPAN=68.f;
    std::vector<unsigned short> g((NG+1)*(NG+1));
    for(int i=0;i<=NG;i++) for(int j=0;j<=NG;j++){
        float x=-SPAN/2+SPAN*i/NG, z=-SPAN/2+SPAN*j/NG;
        float h=islandH(x,z), e=0.35f;
        Vector3 n=Vector3Normalize({islandH(x-e,z)-islandH(x+e,z),2*e,islandH(x,z-e)-islandH(x,z+e)});
        float r=sqrtf(x*x+z*z), slope=1.f-n.y;
        float var=0.85f+0.30f*fbm2(x*0.5f,z*0.5f);
        Vector3 rock={0.46f*var,0.42f*var,0.36f*var}, grass={0.36f*var,0.50f*var,0.25f*var};
        float gm=sstep(0.30f,0.12f,slope)*sstep(1.6f,3.0f,h)*0.9f;
        Vector3 col=Vector3Lerp(rock,grass,gm);
        float wet=sstep(1.2f,0.2f,h); col=Vector3Scale(col,1.f-0.5f*wet);
        col=Vector3Lerp(col,{0.10f,0.15f,0.16f},sstep(0.f,-1.5f,h));
        if(z>4.f&&z<26.f){ float px=x-sinf(z*0.18f)*1.8f;
            float pm=expf(-px*px/2.f)*sstep(0.2f,1.2f,h)*sstep(26.f,22.f,z);
            col=Vector3Lerp(col,{0.36f,0.30f,0.22f},pm*0.7f); }
        col=Vector3Scale(col,0.72f+0.28f*sstep(4.5f,7.5f,r));      // baked AO under tower
        Color c={(unsigned char)(Clamp(col.x,0,1)*255),(unsigned char)(Clamp(col.y,0,1)*255),
                 (unsigned char)(Clamp(col.z,0,1)*255),0};
        g[i*(NG+1)+j]=mb.v({x,h,z},n,c); }
    for(int i=0;i<NG;i++) for(int j=0;j<NG;j++){
        unsigned short a=g[i*(NG+1)+j],b=g[(i+1)*(NG+1)+j],c=g[(i+1)*(NG+1)+j+1],d=g[i*(NG+1)+j+1];
        Vector3 ex=Vector3Add(Vector3Add(mb.N[a],mb.N[b]),Vector3Add(mb.N[c],mb.N[d]));
        mb.quad(a,b,c,d,ex); }
    // --- lighthouse (lathe profile, crisp band edges via duplicated rows) ---
    const float TO=8.0f;   // tower base world height
    std::vector<LP> tower={
        {5.20f,0.00f,STONE},{4.70f,1.50f,STONE},{4.50f,1.70f,TRIM},
        {3.50f,3.20f,WHITE_T},{3.40f,3.40f,WHITE_T},
        {3.033f,9.00f,WHITE_T},{3.033f,9.00f,RED_B},
        {2.704f,14.00f,RED_B},{2.704f,14.00f,WHITE_T},
        {2.30f,20.00f,WHITE_T},{2.55f,20.30f,TRIM},{2.55f,20.60f,TRIM},
        {2.30f,20.60f,RED_D},{3.60f,21.20f,RED_D},{3.60f,21.50f,RED_D},
        {3.30f,21.50f,DECK},{2.05f,21.50f,DECK},{2.05f,21.60f,IRON}};
    lathe(mb,tower,48,TO);
    std::vector<LP> roof={{2.35f,24.60f,RED_D},{2.45f,24.75f,RED_D},{0.12f,26.70f,RED_D},{0.05f,26.85f,IRON}};
    lathe(mb,roof,40,TO);
    std::vector<LP> finial={{0.05f,26.85f,IRON},{0.22f,27.00f,IRON},{0.16f,27.25f,IRON},{0.04f,27.40f,IRON}};
    lathe(mb,finial,20,TO);
    mb.box({0,TO+27.7f,0},{0.06f,0.7f,0.06f},IRON);
    std::vector<LP> core={{0.95f,22.00f,IRON},{0.95f,22.20f,AMBER_E},{0.75f,22.50f,AMBER_E},
        {0.90f,22.90f,AMBER_E},{0.75f,23.30f,AMBER_E},{0.90f,23.70f,AMBER_E},{0.50f,24.00f,IRON},{0.50f,24.30f,IRON}};
    lathe(mb,core,32,TO);
    for(int k=0;k<2;k++){ float ry=k?22.02f:22.52f;   // railing rings
        std::vector<LP> ring={{3.46f,ry,IRON},{3.46f,ry+0.08f,IRON},{3.38f,ry+0.08f,IRON},{3.38f,ry,IRON}};
        lathe(mb,ring,40,TO); }
    for(int k=0;k<16;k++){ float th=2*PI*k/16;         // railing posts
        mb.box({3.42f*cosf(th),TO+22.05f,3.42f*sinf(th)},{0.07f,1.05f,0.07f},IRON); }
    for(int k=0;k<8;k++){ float th=2*PI*k/8;           // lantern mullions
        mb.box({2.05f*cosf(th),TO+23.05f,2.05f*sinf(th)},{0.10f,2.9f,0.10f},IRON); }
    mb.box({0,TO+1.15f,4.78f},{1.25f,2.10f,0.30f},WOOD);      // door + frame + steps
    mb.box({0,TO+1.20f,4.72f},{1.55f,2.35f,0.22f},TRIM);
    mb.box({0,TO+0.85f,5.30f},{1.6f,0.28f,0.7f},STONE);
    mb.box({0,TO+0.55f,5.95f},{1.6f,0.28f,0.7f},STONE);
    mb.box({0,TO+0.25f,6.60f},{1.6f,0.28f,0.7f},STONE);
    float wy[3]={6.5f,11.5f,16.5f};                            // warm windows
    for(int k=0;k<3;k++){ float rr=3.4f-(wy[k]-3.4f)*(1.1f/16.6f);
        mb.box({0,TO+wy[k],rr+0.02f},{0.55f,0.90f,0.12f},WIN_E); }
    // --- shore rocks (faceted, flat-shaded) ---
    for(int k=0;k<14;k++){
        float th=rngf()*2*PI, rr=24.f+rngf()*10.f, s=1.2f+rngf()*2.2f;
        if(k<3) s=3.2f+rngf()*1.2f;
        Vector3 ctr={rr*cosf(th),0,rr*sinf(th)}; ctr.y=islandH(ctr.x,ctr.z)-s*0.35f;
        float seed=rngf()*40.f, var=0.8f+0.4f*rngf();
        const int RL=6, RS=8; Vector3 rp[RL+1][RS];
        for(int il=0;il<=RL;il++) for(int it=0;it<RS;it++){
            float ph=PI*il/RL, tt=2*PI*it/RS;
            Vector3 d={sinf(ph)*cosf(tt),cosf(ph),sinf(ph)*sinf(tt)};
            float rad=s*(0.75f+0.55f*vnoise3(d.x*2.1f+seed,d.y*2.1f,d.z*2.1f));
            rp[il][it]={ctr.x+d.x*rad,ctr.y+d.y*rad*0.72f,ctr.z+d.z*rad}; }
        for(int il=0;il<RL;il++) for(int it=0;it<RS;it++){
            int it2=(it+1)%RS;
            Vector3 a=rp[il][it],b=rp[il][it2],c=rp[il+1][it2],d=rp[il+1][it];
            Vector3 ex=Vector3Normalize(Vector3Subtract(Vector3Scale(Vector3Add(Vector3Add(a,b),Vector3Add(c,d)),0.25f),ctr));
            float shade=(a.y<1.f?0.55f:1.f)*var;
            Color rc={(unsigned char)(87*shade),(unsigned char)(84*shade),(unsigned char)(82*shade),0};
            mb.triFlat(a,b,c,ex,rc); mb.triFlat(a,c,d,ex,rc); } }
    // --- distant islets for horizon depth ---
    struct Isl{ float cx,cz,span,h; } islets[2]={{-200,-280,110,16},{250,-150,80,10}};
    for(auto&is:islets){
        const int NI=24; std::vector<unsigned short> ig((NI+1)*(NI+1));
        auto ih=[&](float x,float z){ float lx=x-is.cx,lz=z-is.cz,r=sqrtf(lx*lx+lz*lz);
            return is.h*powf(Clamp(1.f-powf(r/(is.span*0.45f),2.f),0.f,1.f),1.4f)
                   +fbm2(x*0.05f,z*0.05f)*3.f-1.5f-sstep(is.span*0.4f,is.span*0.5f,r)*4.f; };
        for(int i=0;i<=NI;i++) for(int j=0;j<=NI;j++){
            float x=is.cx-is.span/2+is.span*i/NI, z=is.cz-is.span/2+is.span*j/NI;
            float h=ih(x,z), e=1.2f;
            Vector3 n=Vector3Normalize({ih(x-e,z)-ih(x+e,z),2*e,ih(x,z-e)-ih(x,z+e)});
            ig[i*(NI+1)+j]=mb.v({x,h,z},n,{41,43,51,0}); }
        for(int i=0;i<NI;i++) for(int j=0;j<NI;j++){
            unsigned short a=ig[i*(NI+1)+j],b=ig[(i+1)*(NI+1)+j],c=ig[(i+1)*(NI+1)+j+1],d=ig[i*(NI+1)+j+1];
            mb.quad(a,b,c,d,{0,1,0}); } }
    return mb.upload(); }

static Mesh buildWater(){        // radial grid: dense near shore, sparse at horizon
    MB mb; const int R=72,S=128;
    std::vector<unsigned short> w((R+1)*S);
    for(int i=0;i<=R;i++){ float r=30.f*powf(1.075f,(float)i);
        for(int j=0;j<S;j++){ float th=2*PI*j/S;
            w[i*S+j]=mb.v({r*cosf(th),0,r*sinf(th)},{0,1,0},{255,255,255,0}); } }
    for(int i=0;i<R;i++) for(int j=0;j<S;j++){ int j2=(j+1)%S;
        mb.quad(w[i*S+j],w[i*S+j2],w[(i+1)*S+j2],w[(i+1)*S+j],{0,1,0}); }
    return mb.upload(); }

static Mesh buildGlass(){ MB mb;
    lathe(mb,{{2.02f,21.55f,{200,230,235,255}},{2.02f,24.55f,{200,230,235,255}}},32,8.0f);
    return mb.upload(); }

static Mesh buildGlowQuad(){ MB mb;
    mb.quadP({-1,-1,0},{1,-1,0},{1,1,0},{-1,1,0},{0,0,1},{255,255,255,255});
    return mb.upload(); }

// ---------------------------------------------------------------- shaders
static const char* COMMON=R"(
uniform vec3 uSunDir; uniform vec3 uCamPos; uniform float uTime;
float hash21(vec2 p){ p=fract(p*vec2(123.34,456.21)); p+=dot(p,p+45.32); return fract(p.x*p.y); }
float vnoise(vec2 p){ vec2 i=floor(p); vec2 f=fract(p); f=f*f*(3.0-2.0*f);
  float a=hash21(i),b=hash21(i+vec2(1.0,0.0)),c=hash21(i+vec2(0.0,1.0)),d=hash21(i+vec2(1.0,1.0));
  return mix(mix(a,b,f.x),mix(c,d,f.x),f.y); }
float fbm(vec2 p){ float v=0.0; float a=0.5;
  for(int i=0;i<4;i++){ v+=a*vnoise(p); p=p*2.03+vec2(17.3,9.1); a*=0.5; } return v; }
vec3 skyColor(vec3 d){
  float y=d.y;
  vec3 sd=normalize(vec3(uSunDir.x,0.0,uSunDir.z));
  vec3 dd=normalize(vec3(d.x,0.0001,d.z));
  float sa=pow(max(dot(dd,sd),0.0),3.0);
  vec3 hor=mix(vec3(0.34,0.39,0.50),vec3(0.72,0.39,0.28),sa);
  vec3 col=mix(hor,vec3(0.24,0.29,0.43),smoothstep(0.0,0.22,y));
  col=mix(col,vec3(0.055,0.12,0.25),smoothstep(0.16,0.72,y));
  col=mix(col,hor*0.88,smoothstep(0.0,0.10,-y));
  float s=max(dot(d,uSunDir),0.0);
  col+=vec3(1.0,0.62,0.32)*(pow(s,900.0)*2.6+pow(s,24.0)*0.30+pow(s,5.0)*0.12);
  return col; }
vec3 grade(vec3 c){ c=c/(1.0+0.22*c); float l=dot(c,vec3(0.299,0.587,0.114)); return mix(vec3(l),c,1.07); }
vec3 applyFog(vec3 col,vec3 wp){
  vec3 dv=wp-uCamPos; float dist=length(dv); vec3 vd=dv/max(dist,0.001);
  vec3 fd=vec3(vd.x,clamp(min(vd.y,0.0)*0.25,-0.15,0.0),vd.z);
  fd/=max(length(fd),0.001);
  float f=1.0-exp(-dist*0.0010);
  return mix(col,skyColor(fd),f*0.72); }
)";
static const char* VS_LIT=R"(#version 330
in vec3 vertexPosition; in vec3 vertexNormal; in vec4 vertexColor;
uniform mat4 matModel; uniform mat4 mvp;
out vec3 vWorld; out vec3 vNormal; out vec4 vColor;
void main(){ vec4 wp=matModel*vec4(vertexPosition,1.0); vWorld=wp.xyz;
  vNormal=mat3(matModel)*vertexNormal; vColor=vertexColor;
  gl_Position=mvp*vec4(vertexPosition,1.0); }
)";
static const char* FS_LIT_BODY=R"(
void main(){
  vec3 N=normalize(vNormal);
  vec3 V=normalize(uCamPos-vWorld);
  vec3 L=uSunDir;
  float w=fbm(vWorld.xz*0.33+vWorld.y*0.21);
  vec3 base=vColor.rgb*mix(1.08,1.22,w);
  float nl=clamp((dot(N,L)+0.35)/1.35,0.0,1.0);
  vec3 hemi=mix(vec3(0.24,0.28,0.34),vec3(0.52,0.59,0.68),N.y*0.5+0.5);
  vec3 sunC=vec3(1.00,0.66,0.38);
  vec3 H=normalize(L+V);
  float spec=pow(max(dot(N,H),0.0),42.0)*0.35*nl;
  float rim=pow(1.0-max(dot(N,V),0.0),3.0)*0.30*clamp(dot(L,V)*0.5+0.5,0.0,1.0);
  vec3 col=base*(hemi*1.10+sunC*nl*0.85)+sunC*(spec+rim);
  col+=vColor.rgb*vColor.a*(2.0+0.18*sin(uTime*2.1));
  col=applyFog(col,vWorld);
  finalColor=vec4(grade(col),1.0); }
)";
static const char* VS_SKY=R"(#version 330
in vec3 vertexPosition;
uniform mat4 matModel; uniform mat4 mvp;
out vec3 vWorld;
void main(){ vWorld=(matModel*vec4(vertexPosition,1.0)).xyz;
  gl_Position=mvp*vec4(vertexPosition,1.0); }
)";
static const char* FS_SKY_BODY=R"(
void main(){
  vec3 d=normalize(vWorld-uCamPos);
  vec3 col=skyColor(d);
  if(d.y>0.015){
    vec2 cp=d.xz/(d.y+0.15);
    float f=fbm(cp*0.9+vec2(uTime*0.010,uTime*0.004));
    float band=smoothstep(0.52,0.74,f)*smoothstep(0.015,0.10,d.y)*(1.0-smoothstep(0.35,0.85,d.y));
    vec3 sd=normalize(vec3(uSunDir.x,0.0,uSunDir.z));
    float sa=pow(max(dot(normalize(vec3(d.x,0.0001,d.z)),sd),0.0),3.0);
    vec3 cc=mix(vec3(0.52,0.42,0.52),vec3(1.00,0.68,0.46),sa);
    col=mix(col,cc,band*0.55);
    float f2=fbm(vec2(cp.x*0.35,cp.y*1.6)*1.3+vec2(uTime*0.006,0.0));
    float cir=smoothstep(0.58,0.80,f2)*smoothstep(0.12,0.35,d.y)*(1.0-smoothstep(0.5,0.9,d.y));
    col=mix(col,vec3(0.75,0.55,0.55),cir*0.25); }
  finalColor=vec4(grade(col),1.0); }
)";
static const char* VS_WATER=R"(#version 330
in vec3 vertexPosition;
uniform mat4 matModel; uniform mat4 mvp;
uniform float uTime,uWaveHeight,uWaveSpeed,uSwell;
out vec3 vWorld; out vec3 vNormal; out float vCrest;
void gerstner(vec2 dir,float wl,float amp,inout vec3 p,inout vec3 T,inout vec3 B){
  float k=6.28318/wl; float c=sqrt(9.8/k);
  vec2 d=normalize(dir);
  float f=k*(dot(d,p.xz)-c*uTime*uWaveSpeed);
  float a=amp*uWaveHeight*uSwell;
  float q=0.62/(k*a*4.0+0.0001);
  float S=sin(f),C=cos(f); float WA=k*a;
  p.x+=q*a*d.x*C; p.z+=q*a*d.y*C; p.y+=a*S;
  T+=vec3(-q*d.x*d.x*WA*S, d.x*WA*C, -q*d.x*d.y*WA*S);
  B+=vec3(-q*d.x*d.y*WA*S, d.y*WA*C, -q*d.y*d.y*WA*S); }
void main(){
  vec3 p=vertexPosition;
  vec3 T=vec3(1.0,0.0,0.0), B=vec3(0.0,0.0,1.0);
  gerstner(vec2(1.0,0.3),26.0,0.42,p,T,B);
  gerstner(vec2(0.7,-0.7),13.0,0.25,p,T,B);
  gerstner(vec2(-0.4,0.9),7.5,0.14,p,T,B);
  gerstner(vec2(0.2,-1.0),4.6,0.08,p,T,B);
  vNormal=normalize(cross(B,T));
  vCrest=p.y;
  vWorld=(matModel*vec4(p,1.0)).xyz;
  gl_Position=mvp*vec4(p,1.0); }
)";
static const char* FS_WATER_BODY=R"(
uniform float uWaveHeight;
void main(){
  vec3 N=normalize(vNormal);
  float n1=vnoise(vWorld.xz*0.9+uTime*0.35);
  float n2=vnoise(vWorld.xz*1.9-uTime*0.27);
  N=normalize(N+vec3(n1-0.5,0.0,n2-0.5)*0.30);
  vec3 V=normalize(uCamPos-vWorld);
  float fres=0.025+0.70*pow(1.0-max(dot(N,V),0.0),5.0);
  vec3 R=reflect(-V,N); R.y=max(R.y,0.08);
  vec3 sky=skyColor(normalize(R));
  float r=length(vWorld.xz);
  float shore=1.0-smoothstep(34.0,68.0,r);
  vec3 base=mix(vec3(0.008,0.060,0.105),vec3(0.025,0.235,0.275),shore*0.90);
  base+=vec3(0.02,0.10,0.09)*clamp(vCrest*1.4,0.0,1.0);
  vec3 col=mix(base,sky,fres*0.20);
  vec3 H=normalize(uSunDir+V);
  col+=vec3(1.0,0.60,0.30)*pow(max(dot(N,H),0.0),260.0)*2.2;
  float foamBand=(1.0-smoothstep(45.0,50.0,r))*smoothstep(40.0,44.0,r);
  float fn=vnoise(vWorld.xz*1.4+uTime*0.5);
  float foam=foamBand*smoothstep(0.38,0.72,fn)*0.65;
  foam+=smoothstep(0.55,0.95,vCrest/max(uWaveHeight,0.05))*0.12;
  col=mix(col,vec3(0.82,0.90,0.92),clamp(foam,0.0,1.0));
  col=applyFog(col,vWorld);
  finalColor=vec4(grade(col),1.0); }
)";
static const char* FS_GLASS_BODY=R"(
void main(){
  vec3 N=normalize(vNormal); vec3 V=normalize(uCamPos-vWorld);
  float fr=pow(1.0-abs(dot(N,V)),2.0);
  vec3 col=mix(vec3(0.45,0.62,0.66),vec3(1.0,0.78,0.45),0.35);
  vec3 H=normalize(uSunDir+V);
  col+=vec3(1.0,0.7,0.4)*pow(max(dot(N,H),0.0),120.0)*1.4;
  finalColor=vec4(grade(col),0.14+0.55*fr); }
)";
static const char* VS_GLOW=R"(#version 330
in vec3 vertexPosition;
uniform mat4 matView; uniform mat4 matProjection;
uniform vec3 uCenter,uRight,uUp; uniform float uSize;
out vec2 vUV;
void main(){ vUV=vertexPosition.xy*0.5+0.5;
  vec3 wp=uCenter+(uRight*vertexPosition.x+uUp*vertexPosition.y)*uSize;
  gl_Position=matProjection*matView*vec4(wp,1.0); }
)";
static const char* FS_GLOW=R"(#version 330
in vec2 vUV; out vec4 finalColor; uniform float uIntensity;
void main(){ vec2 q=vUV*2.0-1.0; float d=dot(q,q);
  float a=exp(-d*4.0)*uIntensity;
  finalColor=vec4(vec3(1.0,0.72,0.38)*1.2,a); }
)";

// ---------------------------------------------------------------- app state
static float fov=47.f, distT=92.f, orbitDeg=2.0f, waveH=0.38f, waveSpd=1.0f, renderScale=1.0f;
static bool autoOrbit=true, wire=false, muted=false;
struct SlDef{ const char* label; float mn,mx; int fmt; };
static SlDef SL[6]={{"FOV",35,90,0},{"DIST M",35,145,0},{"ORBIT DEG/S",0,10,1},
                   {"SWELL M",0.05f,1.4f,2},{"WAVE SPD",0.2f,2.2f,2},{"RES %",50,100,0}};
static float getSl(int i){ switch(i){case 0:return fov;case 1:return distT;case 2:return orbitDeg;
    case 3:return waveH;case 4:return waveSpd;default:return renderScale*100.f;} }
static char toastMsg[64]=""; static float toastEnd=0.f;
static void toast(const char*msg,float t){ snprintf(toastMsg,64,"%s",msg); toastEnd=t+2.2f; }

int main(){
    SetConfigFlags(FLAG_MSAA_4X_HINT|FLAG_VSYNC_HINT|FLAG_WINDOW_RESIZABLE|FLAG_WINDOW_HIGHDPI);
    InitWindow(1280,800,"HARROW POINT LIGHT - PHASE 1");
    if(!IsWindowReady()) return 1;
    SetWindowMinSize(640,420);
    rlSetClipPlanes(0.2,6000.0);
    InitAudioDevice();

    // ---- geometry (built once, static on GPU) ----
    Mesh worldMesh=buildWorld(), waterMesh=buildWater(), glassMesh=buildGlass(), glowMesh=buildGlowQuad();
    Mesh skyMesh=GenMeshSphere(1500.f,16,32);
    int totalTris=worldMesh.triangleCount+waterMesh.triangleCount+glassMesh.triangleCount+skyMesh.triangleCount+2;

    // ---- shaders ----
    std::string fsLit=std::string("#version 330\nin vec3 vWorld; in vec3 vNormal; in vec4 vColor;\nout vec4 finalColor;\n")+COMMON+FS_LIT_BODY;
    std::string fsSky=std::string("#version 330\nin vec3 vWorld;\nout vec4 finalColor;\n")+COMMON+FS_SKY_BODY;
    std::string fsWat=std::string("#version 330\nin vec3 vWorld; in vec3 vNormal; in float vCrest;\nout vec4 finalColor;\n")+COMMON+FS_WATER_BODY;
    std::string fsGla=std::string("#version 330\nin vec3 vWorld; in vec3 vNormal; in vec4 vColor;\nout vec4 finalColor;\n")+COMMON+FS_GLASS_BODY;
    Shader litS=LoadShaderFromMemory(VS_LIT,fsLit.c_str());
    Shader skyS=LoadShaderFromMemory(VS_SKY,fsSky.c_str());
    Shader watS=LoadShaderFromMemory(VS_WATER,fsWat.c_str());
    Shader glaS=LoadShaderFromMemory(VS_LIT,fsGla.c_str());
    Shader gloS=LoadShaderFromMemory(VS_GLOW,FS_GLOW);
    bool shadersOk=litS.id&&skyS.id&&watS.id&&glaS.id&&gloS.id;
    Material matWorld=LoadMaterialDefault(),matWater=LoadMaterialDefault(),matSky=LoadMaterialDefault(),
             matGlass=LoadMaterialDefault(),matGlow=LoadMaterialDefault();
    if(shadersOk){ matWorld.shader=litS; matWater.shader=watS; matSky.shader=skyS;
                   matGlass.shader=glaS; matGlow.shader=gloS; }
    int lSun=GetShaderLocation(litS,"uSunDir"),lCam=GetShaderLocation(litS,"uCamPos"),lTim=GetShaderLocation(litS,"uTime");
    int sSun=GetShaderLocation(skyS,"uSunDir"),sCam=GetShaderLocation(skyS,"uCamPos"),sTim=GetShaderLocation(skyS,"uTime");
    int wSun=GetShaderLocation(watS,"uSunDir"),wCam=GetShaderLocation(watS,"uCamPos"),wTim=GetShaderLocation(watS,"uTime"),
        wWH=GetShaderLocation(watS,"uWaveHeight"),wWS=GetShaderLocation(watS,"uWaveSpeed"),wSw=GetShaderLocation(watS,"uSwell");
    int gSun=GetShaderLocation(glaS,"uSunDir"),gCam=GetShaderLocation(glaS,"uCamPos");
    int oCen=GetShaderLocation(gloS,"uCenter"),oRig=GetShaderLocation(gloS,"uRight"),oUp=GetShaderLocation(gloS,"uUp"),
        oSiz=GetShaderLocation(gloS,"uSize"),oInt=GetShaderLocation(gloS,"uIntensity");

    // ---- vignette (generated once) ----
    Image vig=GenImageColor(256,256,BLANK);
    for(int y=0;y<256;y++) for(int x=0;x<256;x++){
        float dx=(x-127.5f)/127.5f, dy=(y-127.5f)/127.5f;
        float d=Clamp(sqrtf(dx*dx+dy*dy)/1.35f,0.f,1.f);
        ((Color*)vig.data)[y*256+x]={0,0,0,(unsigned char)(d*d*110)}; }
    Texture2D vigTex=LoadTextureFromImage(vig); UnloadImage(vig);
    SetTextureFilter(vigTex,TEXTURE_FILTER_BILINEAR);

    // ---- camera rig ----
    const float IYAW=0.35f, IPIT=0.62f;
    float yaw=IYAW-0.18f,yawT=IYAW, pitch=0.62f,pitchT=IPIT, dist=104.f;
    Vector3 target={0,24,0},targetT={0,24,0};
    double lastInput=-10.0, t=0.0;
    float az=-2.25f, el=0.34f;
    Vector3 sunDir=Vector3Normalize({sinf(az)*cosf(el),sinf(el),cosf(az)*cosf(el)});
    Camera3D cam={0}; cam.up={0,1,0}; cam.projection=CAMERA_PERSPECTIVE;

    // ---- audio: procedural ocean, tied to the visible swell ----
    AudioStream stream={0}; bool audioReady=false;
    static int16_t abuf[8192]; double brown=0.0, hiss=0.0;
    auto fillAudio=[&](float swellNorm){
        const int n=8192;
        float amp=0.35f+0.65f*swellNorm;
        for(int i=0;i<n;i++){
            float w1=rngf()*2-1, w2=rngf()*2-1;
            brown=(brown+0.02*w1)*0.995; hiss=hiss*0.92+w2*0.08;
            float s=(float)brown*4.0f*amp+hiss*0.5f*amp*amp;
            s=Clamp(s,-0.95f,0.95f); abuf[i]=(int16_t)(s*32767); }
        UpdateAudioStream(stream,abuf,n); };

    RenderTexture2D rt={0}; bool rtDirty=true;
    int activeSlider=-1; float fps=60.f;
    Vector2 prevTouch[2]={{0,0},{0,0}}; int prevTC=0; float prevPinch=0.f;
    const float PX=12,PY=12,PW=252,PH=336;

    while(!WindowShouldClose()){
        float dt=Clamp(GetFrameTime(),0.0001f,0.05f); t+=dt;
        fps+=(1.f/dt-fps)*0.05f;
        float hudA=Clamp((float)t/1.4f,0.f,1.f);
        float swell=Clamp(0.72f+0.28f*sinf((float)t*0.66f)+0.10f*sinf((float)t*0.23f+1.3f),0.25f,1.15f);
        float swellN=Clamp((swell-0.25f)/0.9f,0.f,1.f);
        int sw=GetScreenWidth(), sh=GetScreenHeight();
        Vector2 mp=GetMousePosition();

        // ---- audio lifecycle ----
        if(!audioReady&&IsAudioDeviceReady()){
            SetAudioStreamBufferSizeDefault(8192);
            stream=LoadAudioStream(22050,16,1);
            fillAudio(swellN); fillAudio(swellN);
            SetAudioStreamVolume(stream,muted?0.f:0.75f);
            PlayAudioStream(stream); audioReady=true; }
        if(audioReady){ while(IsAudioStreamProcessed(stream)) fillAudio(swellN); }

        // ---- UI rects ----
        Rectangle panelR={PX,PY,PW,PH}, muteR={(float)sw-142,12,130,30}, roadR={(float)sw-192,50,180,128};
        bool overPanel=CheckCollisionPointRec(mp,panelR), overMute=CheckCollisionPointRec(mp,muteR),
             overRoad=CheckCollisionPointRec(mp,roadR), overUI=overPanel||overMute||overRoad;
        auto rowY=[&](int i){ return PY+62+i*34; };
        const float TX=PX+12, TW=PW-24;
        auto applySlider=[&](int i,float n){
            float v=SL[i].mn+Clamp(n,0.f,1.f)*(SL[i].mx-SL[i].mn);
            switch(i){ case 0:fov=v;break; case 1:distT=v;break; case 2:orbitDeg=v;break;
                case 3:waveH=v;break; case 4:waveSpd=v;break;
                case 5:{ float q=Clamp(roundf(v/5.f)*5.f,50.f,100.f);
                    if(fabsf(q-renderScale*100.f)>0.1f){ renderScale=q/100.f; rtDirty=true; } break; } } };

        if(IsMouseButtonPressed(MOUSE_BUTTON_LEFT)&&overPanel){
            for(int i=0;i<6;i++) if(CheckCollisionPointRec(mp,{PX,rowY(i)-6,PW,32})){
                activeSlider=i; applySlider(i,(mp.x-TX)/TW); } }
        if(activeSlider>=0&&IsMouseButtonDown(MOUSE_BUTTON_LEFT)) applySlider(activeSlider,(mp.x-TX)/TW);
        if(IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) activeSlider=-1;

        Rectangle btnR[3]; const char* btnT[3]={"RESET",autoOrbit?"AUTO ON":"AUTO OFF",wire?"WIRE ON":"WIRE OFF"};
        for(int i=0;i<3;i++) btnR[i]={PX+12+i*78,PY+270,72,24};
        auto doReset=[&](){ yaw=fmodf(yaw,2*PI); yawT=IYAW; pitchT=IPIT; distT=92.f;
            targetT={0,24,0}; fov=47.f; toast("VIEW RESET",(float)t); };
        if(IsMouseButtonPressed(MOUSE_BUTTON_LEFT)){
            if(CheckCollisionPointRec(mp,btnR[0])) doReset();
            if(CheckCollisionPointRec(mp,btnR[1])){ autoOrbit=!autoOrbit; toast(autoOrbit?"AUTO-ORBIT ON":"AUTO-ORBIT OFF",(float)t); }
            if(CheckCollisionPointRec(mp,btnR[2])){ wire=!wire; toast(wire?"WIREFRAME ON":"WIREFRAME OFF",(float)t); }
            if(overMute){ muted=!muted; if(audioReady) SetAudioStreamVolume(stream,muted?0.f:0.75f);
                toast(muted?"SOUND OFF":"SOUND ON",(float)t); } }

        // ---- camera input ----
        int tc=GetTouchPointCount();
        bool camBlock=overUI||activeSlider>=0;
        if(tc==0&&!camBlock){
            Vector2 md=GetMouseDelta();
            if(IsMouseButtonDown(MOUSE_BUTTON_LEFT)&&(fabsf(md.x)+fabsf(md.y)>0)){
                yawT-=Clamp(md.x,-200.f,200.f)*0.0045f; pitchT+=Clamp(md.y,-200.f,200.f)*0.0045f; lastInput=t; }
            if(IsMouseButtonDown(MOUSE_BUTTON_RIGHT)&&(fabsf(md.x)+fabsf(md.y)>0)){
                Vector3 eye={target.x+dist*cosf(pitch)*sinf(yaw),target.y+dist*sinf(pitch),target.z+dist*cosf(pitch)*cosf(yaw)};
                Vector3 fwd=Vector3Normalize({target.x-eye.x,0,target.z-eye.z});
                Vector3 rgt=Vector3Normalize(Vector3CrossProduct(fwd,{0,1,0}));
                float k=dist*0.0012f;
                targetT=Vector3Add(targetT,Vector3Scale(rgt,-md.x*k));
                targetT=Vector3Add(targetT,Vector3Scale(fwd,md.y*k));
                float tl=sqrtf(targetT.x*targetT.x+targetT.z*targetT.z);
                if(tl>60.f){ targetT.x*=60.f/tl; targetT.z*=60.f/tl; }
                lastInput=t; }
            float wheel=GetMouseWheelMoveV().y;
            if(wheel!=0&&!overUI){ distT*=powf(0.88f,wheel); lastInput=t; } }
        if(tc==1&&!camBlock){ Vector2 tp=GetTouchPosition(0);
            if(prevTC==1){ yawT-=(tp.x-prevTouch[0].x)*0.006f; pitchT+=(tp.y-prevTouch[0].y)*0.006f; lastInput=t; } }
        if(tc==2){ Vector2 t0=GetTouchPosition(0),t1=GetTouchPosition(1);
            float pd=Vector2Distance(t0,t1);
            if(prevTC==2&&prevPinch>1.f&&pd>1.f){ distT*=prevPinch/pd; lastInput=t; }
            prevPinch=pd; }
        if(tc>=1&&tc<=2){ prevTouch[0]=GetTouchPosition(0); if(tc==2)prevTouch[1]=GetTouchPosition(1); }
        prevTC=tc;
        if(IsKeyPressed(KEY_R)) doReset();
        if(IsKeyPressed(KEY_A)){ autoOrbit=!autoOrbit; toast(autoOrbit?"AUTO-ORBIT ON":"AUTO-ORBIT OFF",(float)t); }
        if(IsKeyPressed(KEY_W)){ wire=!wire; toast(wire?"WIREFRAME ON":"WIREFRAME OFF",(float)t); }
        if(IsKeyPressed(KEY_M)){ muted=!muted; if(audioReady)SetAudioStreamVolume(stream,muted?0.f:0.75f);
            toast(muted?"SOUND OFF":"SOUND ON",(float)t); }
        if(IsKeyPressed(KEY_F)){ ToggleFullscreen(); rtDirty=true; toast("FULLSCREEN",(float)t); }
        if(IsKeyDown(KEY_LEFT)){ yawT+=1.6f*dt; lastInput=t; } if(IsKeyDown(KEY_RIGHT)){ yawT-=1.6f*dt; lastInput=t; }
        if(IsKeyDown(KEY_UP)){ pitchT+=1.2f*dt; lastInput=t; } if(IsKeyDown(KEY_DOWN)){ pitchT-=1.2f*dt; lastInput=t; }
        if(IsKeyDown(KEY_EQUAL)||IsKeyDown(KEY_KP_ADD)){ distT*=powf(0.5f,dt); lastInput=t; }
        if(IsKeyDown(KEY_MINUS)||IsKeyDown(KEY_KP_SUBTRACT)){ distT*=powf(2.f,dt); lastInput=t; }

        if(autoOrbit&&t-lastInput>6.0) yawT+=orbitDeg*DEG2RAD*dt;
        distT=Clamp(distT,35.f,145.f);
        float minPitch=asinf(Clamp((1.4f-targetT.y)/distT,-0.99f,0.99f));
        pitchT=Clamp(pitchT,std::max(-0.02f,minPitch),1.45f);
        float ka=1.f-expf(-8.f*dt), kd=1.f-expf(-3.2f*dt);
        yaw+=(yawT-yaw)*ka; pitch+=(Clamp(pitchT,std::max(-0.02f,minPitch),1.45f)-pitch)*ka;
        dist+=(distT-dist)*kd; target=Vector3Lerp(target,targetT,ka);
        Vector3 eye={target.x+dist*cosf(pitch)*sinf(yaw),target.y+dist*sinf(pitch),target.z+dist*cosf(pitch)*cosf(yaw)};
        if(eye.y<1.4f) eye.y=1.4f;
        cam.position=eye; cam.target=target; cam.fovy=fov;

        // ---- render target management ----
        if(rtDirty||IsWindowResized()){
            if(rt.texture.id){ UnloadRenderTexture(rt); rt={0}; }
            if(renderScale<0.999f){
                rt=LoadRenderTexture((int)(GetRenderWidth()*renderScale),(int)(GetRenderHeight()*renderScale));
                SetTextureFilter(rt.texture,TEXTURE_FILTER_BILINEAR); }
            rtDirty=false; }
        bool useRT=renderScale<0.999f&&rt.texture.id>0;

        // ---- per-frame uniforms (few scalars, no allocations) ----
        float tf=(float)t;
        SetShaderValue(litS,lSun,&sunDir,SHADER_UNIFORM_VEC3); SetShaderValue(litS,lCam,&eye,SHADER_UNIFORM_VEC3);
        SetShaderValue(litS,lTim,&tf,SHADER_UNIFORM_FLOAT);
        SetShaderValue(skyS,sSun,&sunDir,SHADER_UNIFORM_VEC3); SetShaderValue(skyS,sCam,&eye,SHADER_UNIFORM_VEC3);
        SetShaderValue(skyS,sTim,&tf,SHADER_UNIFORM_FLOAT);
        SetShaderValue(watS,wSun,&sunDir,SHADER_UNIFORM_VEC3); SetShaderValue(watS,wCam,&eye,SHADER_UNIFORM_VEC3);
        SetShaderValue(watS,wTim,&tf,SHADER_UNIFORM_FLOAT); SetShaderValue(watS,wWH,&waveH,SHADER_UNIFORM_FLOAT);
        SetShaderValue(watS,wWS,&waveSpd,SHADER_UNIFORM_FLOAT); SetShaderValue(watS,wSw,&swell,SHADER_UNIFORM_FLOAT);
        SetShaderValue(glaS,gSun,&sunDir,SHADER_UNIFORM_VEC3); SetShaderValue(glaS,gCam,&eye,SHADER_UNIFORM_VEC3);
        Vector3 glowC={0,52.7f,0}, fwd=Vector3Normalize(Vector3Subtract(target,eye)),
                rig=Vector3Normalize(Vector3CrossProduct(fwd,{0,1,0})), up2=Vector3CrossProduct(rig,fwd);
        float gSize=10.5f, gInt=0.85f+0.12f*sinf(tf*2.1f);
        SetShaderValue(gloS,oCen,&glowC,SHADER_UNIFORM_VEC3); SetShaderValue(gloS,oRig,&rig,SHADER_UNIFORM_VEC3);
        SetShaderValue(gloS,oUp,&up2,SHADER_UNIFORM_VEC3); SetShaderValue(gloS,oSiz,&gSize,SHADER_UNIFORM_FLOAT);
        SetShaderValue(gloS,oInt,&gInt,SHADER_UNIFORM_FLOAT);

        // ---- render: 5 draw calls ----
        BeginDrawing();
        if(useRT) BeginTextureMode(rt);
        ClearBackground({10,16,26,255});
        BeginMode3D(cam);
        rlDisableDepthTest(); rlDisableDepthMask(); rlDisableBackfaceCulling();
        DrawMesh(skyMesh,matSky,MatrixIdentity());
        rlEnableDepthTest(); rlEnableDepthMask(); rlEnableBackfaceCulling();
        if(wire) rlEnableWireMode();
        Matrix worldTransform=MatrixScale(1.70f,1.70f,1.70f);
        DrawMesh(worldMesh,matWorld,worldTransform);
        DrawMesh(waterMesh,matWater,MatrixIdentity());
        if(wire) rlDisableWireMode();
        rlDisableDepthMask(); rlDisableBackfaceCulling();
        DrawMesh(glassMesh,matGlass,worldTransform);
        rlEnableBackfaceCulling();
        rlSetBlendMode(RL_BLEND_ADDITIVE);
        DrawMesh(glowMesh,matGlow,MatrixIdentity());
        rlSetBlendMode(RL_BLEND_ALPHA);
        rlEnableDepthMask();
        EndMode3D();
        if(useRT){ EndTextureMode();
            DrawTexturePro(rt.texture,{0,0,(float)rt.texture.width,-(float)rt.texture.height},
                {0,0,(float)sw,(float)sh},{0,0},0,WHITE); }
        DrawTexturePro(vigTex,{0,0,256,256},{0,0,(float)sw,(float)sh},{0,0},0,WHITE);

        // ---- HUD ----
        Font font=GetFontDefault();
        auto CC=[&](Color c,float a=1.f){ return Fade(c,a*hudA); };
        Color amber={255,176,64,255},txt={235,232,225,255},dim={140,150,160,255},red={214,69,65,255},teal={64,190,180,255};
        auto text=[&](const char*s,float x,float y,float sz,Color c){ DrawTextEx(font,s,{x,y},sz,1,c); };
        DrawRectangleRounded({PX-1,PY-1,PW+2,PH+2},0.06f,6,CC(amber,0.35f));
        DrawRectangleRounded(panelR,0.06f,6,CC({8,14,22,255},0.86f));
        DrawCircleV({PX+16,PY+20},4,CC(red,0.6f+0.4f*sinf(tf*2.1f)));
        text("HARROW POINT LIGHT",PX+28,PY+10,20,CC(txt));
        text("PHASE 1/5 - FOUNDATION",PX+12,PY+36,10,CC(amber));
        DrawRectangle((int)(PX+12),(int)(PY+50),40,3,CC(amber,0.9f));
        bool hoverAny=false;
        for(int i=0;i<6;i++){
            float y=rowY(i), v=getSl(i), n=(v-SL[i].mn)/(SL[i].mx-SL[i].mn);
            bool hov=CheckCollisionPointRec(mp,{PX,y-6,PW,32})||activeSlider==i;
            if(hov) hoverAny=true;
            text(SL[i].label,TX,y,10,CC(hov?txt:dim));
            char vb[32];
            if(SL[i].fmt==0) snprintf(vb,32,"%.0f",v);
            else if(SL[i].fmt==1) snprintf(vb,32,"%.1f",v);
            else snprintf(vb,32,"%.2f",v);
            float vw=MeasureTextEx(font,vb,10,1).x;
            text(vb,TX+TW-vw,y,10,CC(amber));
            DrawRectangleRounded({TX,y+18,TW,4},0.5f,4,CC({30,42,54,255}));
            DrawRectangleGradientH((int)TX,(int)(y+18),(int)(TW*n),4,CC(teal,0.9f),CC(amber,0.9f));
            DrawCircleV({TX+TW*n,y+20},hov?6.f:5.f,CC(txt));
            if(hov) DrawCircleLines((int)(TX+TW*n),(int)(y+20),8,CC(amber,0.8f)); }
        for(int i=0;i<3;i++){
            bool hov=CheckCollisionPointRec(mp,btnR[i]); if(hov) hoverAny=true;
            bool on=(i==1&&autoOrbit)||(i==2&&wire);
            DrawRectangleRounded(btnR[i],0.25f,6,CC(hov?Color{38,52,68,255}:Color{24,34,46,255}));
            if(on) DrawRectangleRoundedLinesEx(btnR[i],0.25f,6,1.5f,CC(i==2?red:amber,0.9f));
            float tw2=MeasureTextEx(font,btnT[i],10,1).x;
            text(btnT[i],btnR[i].x+(72-tw2)/2,btnR[i].y+7,10,CC(on?(i==2?red:amber):txt)); }
        text(TextFormat("FPS %03d  TRIS %.1fK  CALLS 5",(int)fps,totalTris/1000.f),TX,PY+304,10,CC(dim));
        text(TextFormat("%dx%d  SCALE %.0f%%  MSAA 4X%s",sw,sh,renderScale*100.f,shadersOk?"":"  [FALLBACK]"),TX,PY+318,10,CC(dim));
        // mute (single top control)
        bool mh=CheckCollisionPointRec(mp,muteR); if(mh) hoverAny=true;
        DrawRectangleRounded(muteR,0.3f,6,CC(mh?Color{38,52,68,255}:Color{8,14,22,255},0.86f));
        DrawRectangleRoundedLinesEx(muteR,0.3f,6,1.f,CC(muted?red:amber,0.5f));
        Vector2 ic={muteR.x+16,muteR.y+15};
        DrawRectangle((int)(ic.x-5),(int)(ic.y-3),4,6,CC(txt));
        DrawTriangle({ic.x-1,ic.y-6},{ic.x-1,ic.y+6},{ic.x+5,ic.y},CC(txt));
        if(muted){ DrawLineEx({ic.x+8,ic.y-5},{ic.x+16,ic.y+5},2,CC(red));
                   DrawLineEx({ic.x+16,ic.y-5},{ic.x+8,ic.y+5},2,CC(red)); }
        else { DrawRing({ic.x+5,ic.y},7,8.5f,-40,40,10,CC(amber));
               DrawRing({ic.x+5,ic.y},11,12.5f,-40,40,10,CC(amber,0.6f)); }
        text(muted?"SOUND OFF":"SOUND ON",muteR.x+40,muteR.y+10,10,CC(muted?red:txt));
        // roadmap
        DrawRectangleRounded(roadR,0.08f,6,CC({8,14,22,255},0.7f));
        text("BUILD ROADMAP",roadR.x+12,roadR.y+10,10,CC(dim));
        const char* phases[5]={"01 FOUNDATION","02 OCEAN SIM","03 BEAM + LIGHT","04 WORLD DETAIL","05 POLISH + SHIP"};
        for(int i=0;i<5;i++){ float y=roadR.y+28+i*19;
            if(i==0){ DrawCircleV({roadR.x+16,y+5},3,CC(amber)); text(phases[i],roadR.x+26,y,10,CC(amber)); }
            else { DrawCircleLines((int)(roadR.x+16),(int)(y+5),3,CC(dim,0.6f)); text(phases[i],roadR.x+26,y,10,CC(dim,0.6f)); } }
        text("L-DRAG ORBIT   WHEEL ZOOM   R-DRAG PAN",12,(float)sh-42,10,CC(dim,0.85f));
        text("R RESET   A AUTO   W WIRE   M SOUND   F FULLSCREEN",12,(float)sh-28,10,CC(dim,0.85f));
        if(t<toastEnd){
            float a=Clamp((toastEnd-(float)t)/0.4f,0.f,1.f)*hudA;
            float tw3=MeasureTextEx(font,toastMsg,10,1).x;
            Rectangle tr={(sw-tw3)/2-12,(float)sh-70,tw3+24,22};
            DrawRectangleRounded(tr,0.4f,6,Fade({10,16,24,255},0.9f*a));
            DrawRectangleRoundedLinesEx(tr,0.4f,6,1.f,Fade(amber,0.7f*a));
            text(toastMsg,tr.x+12,tr.y+6,10,Fade(txt,a)); }
        SetMouseCursor(hoverAny?MOUSE_CURSOR_POINTING_HAND:MOUSE_CURSOR_ARROW);
        EndDrawing();
    }

    if(audioReady){ UnloadAudioStream(stream); }
    CloseAudioDevice();
    UnloadTexture(vigTex);
    if(rt.texture.id) UnloadRenderTexture(rt);
    UnloadMesh(worldMesh); UnloadMesh(waterMesh); UnloadMesh(glassMesh); UnloadMesh(glowMesh); UnloadMesh(skyMesh);
    UnloadShader(litS); UnloadShader(skyS); UnloadShader(watS); UnloadShader(glaS); UnloadShader(gloS);
    CloseWindow();
    return 0;
}