R"HLSL(
ByteAddressBuffer src : register(t0);
RWByteAddressBuffer dst : register(u0);
cbuffer Params : register(b0) { uint opcode; uint factor; uint bias; }

float3 unpack(uint c) { return float3(c&255,(c>>8)&255,(c>>16)&255)/255.; }
float hash(float2 p) { return frac(sin(dot(p,float2(127.1,311.7)))*43758.5453); }
float3 sky(float3 ray) {
 float3 zenith=float3(.008,.011,.043), dusk=float3(.12,.14,.32);
 float3 c=lerp(zenith,dusk,exp(-max(0.,ray.y)*9));
 c+=float3(.67,.21,.12)*pow(saturate(dot(ray,normalize(float3(-.48,.02,1)))),19);
 float2 s=ray.xy*300;
 float star=hash(floor(s));
 if(star>.991)c+=(1.-smoothstep(0.,.38,length(frac(s)-.5)))*(.25+star);
 return c;
}
float3 horizon(float3 o,float3 d) {
 float3 skyColor=sky(d);
 float t=max(0.,(-1.27-o.y)/min(-.0001,d.y));
 float2 p=(o+t*d).xz;
 float2 g=abs(frac(p*1.5-.5)-.5);
 float grid=1.-smoothstep(0.,clamp(.003*t,.008,.2),min(g.x,g.y));
 float arc=abs(length(p)-2.21);
 float3 floorColor=float3(.011,.019,.054)+grid*float3(.045,.18,.25)*exp(-t*.045);
 floorColor+=float3(.05,.73,.78)*exp(-arc*65.);
 floorColor+=float3(.04,.23,.29)*exp(-length(p)*.9);
 return lerp(floorColor,skyColor,(d.y>=-.0001||t<=0.)?1.:saturate(t*.027));
}
// Nine guest-defined spheres, a reflective ground plane and a distant softbox.
float3 trace(float3 ro,float3 rd) {
 float dist=1000; int hit=-1; float3 norm=0;
 float glow=0;
 [loop]for(int i=0;i<9;i++){
 float4 sphere=float4(asint(src.Load4(32+i*20)))/1024.;
 float3 delta=ro-sphere.xyz;
 float b=dot(delta,rd), h=dot(delta,delta)-b*b;
 float radius=clamp(sphere.w,.04,2.);
 float disc=radius*radius-h;
 if(i==0)glow=.15*exp(-max(0.,sqrt(max(0.,h))-radius)*6.);
 if(disc>0){
 float t=-b-sqrt(disc);
 if(t>.001 && t<dist){dist=t;hit=i;norm=normalize(delta+t*rd);}
 }
 }
 float3 result=horizon(ro,rd)+glow*float3(.1,.8,1.);
 if(hit>=0){
 float3 paint=unpack(src.Load(48+hit*20));
 float3 ref=reflect(rd,norm);
 float3 light=normalize(float3(-.6,1,-.55));
 float spec=pow(saturate(dot(ref,light)),36);
 float edge=pow(1.-saturate(dot(norm,-rd)),2.5);
 float3 env=horizon(ro+rd*dist,ref);
 float3 c=paint*(.055+.9*saturate(dot(norm,light)))+env*(.32+.54*edge);
 c+=float3(.35,.82,1.)*(.37+edge)*pow(saturate(norm.x*.88+norm.y*.45),6);
 c+=float3(1.,.97,.86)*spec+edge*paint;
 if(hit==0){
 float3 p=norm;
 float a=src.Load(4)*.012;
 float wave=sin(26*p.y+3*sin(p.x*5+a)+sin(8*p.z-a));
 c+=paint*(.15+.26*wave+.6*smoothstep(.84,.99,wave));
 }
 result=c;
 }
 return result;
}
[numthreads(8,8,1)]
void main(uint3 pos:SV_DispatchThreadID){
 uint offset=4*(pos.x+640*pos.y);
 if(opcode==0){dst.Store(offset,src.Load(offset)*factor+bias);return;}
 if(opcode==4){dst.Store(offset,src.Load(offset));return;}
 // Row-major 128 x 128 unsigned matrix multiplication with modular arithmetic.
 if(opcode==3){
 uint acc=0;
 if(offset>=65536)dst.Store(offset,0);
 if(pos.x<128 && pos.y<128){
 [loop]for(uint k=0;k<128;k++)acc+=src.Load(4*(pos.y*128+k))*src.Load(4*(16384+k*128+pos.x));
 dst.Store(4*(pos.y*128+pos.x),acc);
 }
 return;
 }
 float2 uv=(float2(pos.xy)+.5-float2(320,180))/360.;
 float2 cursor=float2(src.Load(8),src.Load(12));
 float ang=(cursor.x-320)*.004;
 float3 ro=float3(sin(ang)*6.,1.1+(360.-cursor.y)*.006,-cos(ang)*6.);
 float3 forward=normalize(-ro),right=normalize(cross(float3(0,1,0),forward)),up=cross(forward,right);
 float3 dir=normalize(forward*(clamp(src.Load(16),70u,160u)*.011)+right*uv.x-up*uv.y);
 float3 color=trace(ro,dir);
 color*=1.-.22*dot(uv,uv);
 color=pow(saturate(1.-exp(-color*1.7)),.55);
 float2 mouse=abs(float2(pos.xy)-cursor);
 if((max(mouse.x,mouse.y)<8. && min(mouse.x,mouse.y)<1.) || abs(length(mouse)-11.)<.65)color=float3(.92,.98,1.);
 uint3 rgb=uint3(color*255.+.5);
 uint pixel=rgb.r|(rgb.g<<8)|(rgb.b<<16)|0xff000000;
 dst.Store(offset,offset==0?(0xff000000|(src.Load(4)&0xffffff)):pixel);
}
)HLSL"



