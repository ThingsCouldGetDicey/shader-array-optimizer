#version 460
layout(set=0,binding=0,std140) uniform Data { vec4 table[256]; } data;
layout(push_constant) uniform Control { uint mode; } control;
layout(location=0) out vec4 color;
void main(){
 uint x=uint(gl_FragCoord.x),y=uint(gl_FragCoord.y);
 uint i=(x+y*control.mode)&1u;
 vec4 v=data.table[(x+3u*y)%256u];
 float a[2];uint b[2];
 a[0]=v.x;a[1]=v.y;
 b[0]=floatBitsToUint(v.z);b[1]=floatBitsToUint(v.w);
#ifdef PARTIAL
 float bad[2];bad[0]=v.x;
#endif
 for(uint k=0u;k<6u;k++){
   uint index=(i+k)&1u;
   if(((x+k)&2u)!=0u){
     a[index]=a[1u-index]*0.5+v.z;
     b[index]=b[1u-index]^floatBitsToUint(v.x);
   }else{
     a[0]=a[0]*0.5+v.w;
     b[1]=b[1]^floatBitsToUint(v.y);
   }
 }
#ifdef PARTIAL
 // The other cell is only initialized on one branch; no scalar promotion.
 if(i==1u)bad[1]=v.y;
 float c=bad[i];
#else
 float c=a[i];
#endif
 color=vec4(fract(a[0]+a[1]),fract(c),float(b[i]&255u)/255.0,0.03125);
}
