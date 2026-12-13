#version 460
layout(set=0,binding=0,std140) uniform Data { vec4 table[256]; } data;
layout(push_constant) uniform Control { int mode; } control;
layout(location=0) out vec4 color;
void main() {
#ifndef DIRECT
 float mats[96];float a[6],b[6],c[6],d[6],e[6],f[6],g[6],h[6],i0[6],j0[6],k0[6];
 for(uint i=0;i<6;i++){
  for(uint j=0;j<4;j++)for(uint k=0;k<4;k++)mats[i*16+j*4+k]=data.table[197+i*4+j][k];
  vec4 v=data.table[221+i];a[i]=v.x;b[i]=v.y;c[i]=v.z;
  v=data.table[227+i];d[i]=v.x;e[i]=v.y;f[i]=v.z;g[i]=v.w;
  v=data.table[233+i];h[i]=v.x;i0[i]=v.y;j0[i]=v.z;k0[i]=v.w;
 }
#define MAT(k) mats[k]
#define A(k) a[k]
#define B(k) b[k]
#define C(k) c[k]
#define D(k) d[k]
#define E(k) e[k]
#define F(k) f[k]
#define G(k) g[k]
#define H(k) h[k]
#define I(k) i0[k]
#define J(k) j0[k]
#define K(k) k0[k]
#else
#define MAT(k) data.table[197+((k)>>2)][(k)&3]
#define A(k) data.table[221+(k)].x
#define B(k) data.table[221+(k)].y
#define C(k) data.table[221+(k)].z
#define D(k) data.table[227+(k)].x
#define E(k) data.table[227+(k)].y
#define F(k) data.table[227+(k)].z
#define G(k) data.table[227+(k)].w
#define H(k) data.table[233+(k)].x
#define I(k) data.table[233+(k)].y
#define J(k) data.table[233+(k)].z
#define K(k) data.table[233+(k)].w
#endif
 vec2 p=gl_FragCoord.xy/vec2(2560,1440);
 uint idx=uint(gl_FragCoord.x+gl_FragCoord.y*float(control.mode))%6u;
 uint q=idx*16;
 vec4 r=vec4(
 fma(p.y,MAT(q+4),p.x*MAT(q))+MAT(q+8)+MAT(q+12),
 fma(p.y,MAT(q+5),p.x*MAT(q+1))+MAT(q+9)+MAT(q+13),
 fma(p.y,MAT(q+6),p.x*MAT(q+2))+MAT(q+10)+MAT(q+14),
 fma(p.y,MAT(q+7),p.x*MAT(q+3))+MAT(q+11)+MAT(q+15));
 r+=vec4(A(idx)+B(idx)+C(idx),D(idx)+E(idx)+F(idx)+G(idx),H(idx)+I(idx),J(idx)+K(idx));
 color=vec4(fract(r.xyz*.125),.03125);
}
