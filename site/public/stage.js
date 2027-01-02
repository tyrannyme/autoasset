// A dark room with a floor, a wall and real light in it. Plain WebGL 2, no library.
import { turn, PITCH, HALF, EYE_AT } from "./hold.js";

const S = Math.sin(PITCH),
  C = Math.cos(PITCH);
const WALL = -3.1;

const head =
  "#version 300 es\nprecision highp float;precision highp int;precision highp sampler2DShadow;\n";
const ROT = "vec3 rot(vec4 q,vec3 v){return v+2.*cross(q.xyz,cross(q.xyz,v)+q.w*v);}\n";
const VS =
  head +
  ROT +
  `
layout(location=0) in vec3 aP; layout(location=1) in vec3 aN; layout(location=2) in vec4 aC; layout(location=3) in vec2 aU;
uniform mat4 uView; uniform vec4 uQ; uniform vec3 uAt; uniform float uSize, uMirror, uFloor;
out vec3 vW, vN, vC; flat out float vM; out vec2 vU;
void main(){
  vN=rot(uQ,aN); vW=rot(uQ,aP*uSize)+uAt; vC=aC.rgb; vM=floor(aC.a*255.+.5); vU=aU;
  vec3 p=vW; if(uMirror>.5)p.y=2.*uFloor-p.y;
  gl_Position=uView*vec4(p,1.);
}`;
// What every surface shares: the lights, their shadows, the screen's glow.
const LIGHT =
  head +
  ROT +
  `
uniform vec3 uEye, uKey, uTint, uGlow, uBack; uniform sampler2DShadow uShade; uniform sampler2D uBlock; uniform mat4 uSun; uniform vec3 uSunSize;
uniform vec3 uPane[4]; uniform vec3 uLooks; uniform float uSpin, uKeyPower, uTintPower, uFloor;
const float PI=3.14159265;
vec2 disc(int i,float n){float a=float(i)*2.39996323+uSpin; return sqrt((float(i)+.5)/n)*vec2(cos(a),sin(a));}
float shade(vec3 w,vec3 n){
  vec4 s=uSun*vec4(w+n*.014,1.); vec3 p=s.xyz*.5+.5;
  if(any(lessThan(p.xy,vec2(.002)))||any(greaterThan(p.xy,vec2(.998))))return 1.;
  float z=p.z-.0012, sum=0., k=0., deep=uSunSize.z;
  float a=6.2832*fract(52.9829189*fract(dot(gl_FragCoord.xy,vec2(.06711056,.00583715)))), ca=cos(a), sa=sin(a); mat2 own=mat2(ca,sa,-sa,ca); // each pixel looks in its own spots
  for(int i=0;i<int(uLooks.x);i++){float d=texture(uBlock,p.xy+own*disc(i,uLooks.x)*.34/uSunSize.xy).r; if(d<z){sum+=d;k+=1.;}}
  if(k<.5)return 1.;
  float r=clamp((z-sum/k)*deep*.24,.008,.42), o=0.;
  for(int i=0;i<int(uLooks.y);i++)o+=texture(uShade,vec3(p.xy+disc(i,uLooks.y)*r/uSunSize.xy,z));
  return o/uLooks.y;
}
float falloff(vec3 w){vec3 d=uKey*5.4-w; return 29.16/dot(d,d);}
// how much of a glowing pane a surface sees
vec3 arc(vec3 a,vec3 b){float c=clamp(dot(a,b),-.9999,.9999); return cross(a,b)*(acos(c)/sqrt(1.-c*c));}
float seen(vec3 w,vec3 n){
  vec3 f=cross(uPane[1]-uPane[0],uPane[3]-uPane[0]); if(dot(w-uPane[0],f)<=0.)return 0.;
  vec3 a=normalize(uPane[0]-w),b=normalize(uPane[1]-w),c=normalize(uPane[2]-w),d=normalize(uPane[3]-w);
  return max(0.,-dot(arc(a,b)+arc(b,c)+arc(c,d)+arc(d,a),n)/(2.*PI));
}
float pane(vec3 r,vec3 c,vec3 u,vec3 v,vec2 h,float s){
  float d=dot(r,c); if(d<=0.)return 0.; vec2 p=abs(vec2(dot(r,u),dot(r,v))/d);
  vec2 e=1.-smoothstep(h-s,h+s,p); return e.x*e.y;
}
float hash(vec2 p){p=fract(p*vec2(.1031,.11369)); p+=dot(p,p.yx+33.33); return fract((p.x+p.y)*p.x*7.13);}
float cloud(vec2 p){vec2 i=floor(p),f=fract(p);f=f*f*(3.-2.*f);return mix(mix(hash(i),hash(i+vec2(1,0)),f.x),mix(hash(i+vec2(0,1)),hash(i+vec2(1,1)),f.x),f.y);}
// the wall far behind, lit from its foot in the tool's colour
vec3 wall(vec3 w,float wide){
  float y=w.y-uFloor, x=w.x;
  float key=exp(-(x+.5)*(x+.5)*.10-(y-1.1)*(y-1.1)*.16);
  return vec3(.040,.0408,.0435)*(key*.62*uKeyPower+.13)+uTint*uTintPower*.26*exp(-x*x*.20)*(.75*exp(-y*2.6)+.25*exp(-y*1.0));
}
`;
const FS =
  LIGHT +
  `
in vec3 vW, vN, vC; flat in float vM; in vec2 vU; out vec4 o;
uniform sampler2D uAO, uLabel; uniform float uKind, uHasAO, uMirror; 
void main(){
  if(uMirror>.5&&vW.y<uFloor-.002)discard;
  vec3 N=normalize(vN), V=normalize(uEye-vW), base=pow(vC,vec3(2.2));
  if(uMirror>.5){vec3 e=uEye; e.y=2.*uFloor-e.y; V=normalize(e-vW);}
  float ao=uHasAO>.5?texture(uAO,vU).r:1., m=vM, high=vW.y-uFloor;
  float gloss=.15, f0=.04, shine=1., metal=0., brush=1.; vec3 lit=vec3(0.);
  if(uKind<1.5){gloss=.34;shine=.5;}
  else if(uKind<2.5){base=vec3(.60,.603,.612);gloss=.2;f0=.06;lit=vec3(.10)*max(0.,N.z);}
  else if(m<10.5){base=vec3(.017,.0175,.0195);gloss=.30;f0=.09;}
  else if(m<11.5){base=vec3(.16);gloss=.22;f0=.62;metal=1.;}
  else if(m<12.5){gloss=.2;lit=base*.42;base*=.34;}
  else if(m<13.5){base=vec3(.004);gloss=.05;f0=.045;shine=.55;lit=pow(texture(uLabel,vU).rgb,vec3(2.2));}
  else if(m>14.5){ // brushed aluminium
    base=vec3(.13,.132,.137);gloss=.75;f0=.40;metal=1.;
    float b=cloud(vec2(vU.x*3.,vU.y*190.))*.6+cloud(vec2(vU.x*7.+9.,vU.y*430.))*.4; N=normalize(N+vec3(0.,(b-.5)*.10,0.)); base*=.9+.2*b; brush=.8+.4*b;}
  else {base=pow(texture(uLabel,vU).rgb,vec3(2.2));gloss=.3;shine=.45;}
  float name=uKind>1.5&&uKind<2.5?1.:0.;
  float n=dot(N,uKey), sh=uMirror>.5?1.:shade(vW,N);
  float key=clamp(n*.9+.1,0.,1.)*mix(smoothstep(-.02,.2,n)*sh,1.,.05)*falloff(vW);
  float sky=N.y*.5+.5;
  vec3 many=max(vec3(ao),((ao*(2.0404*base-.3324)+(-4.7951*base+.6417))*ao+(2.7552*base+.6903))*ao);
  vec3 front=normalize(vec3(.35,.25,1.));
  vec3 light=many*(mix(.07,.22,sky)+.34*max(0.,dot(N,front)))+.98*uKeyPower*key*(1.-name*clamp((uKey.z-.47)*1.7,0.,.45));
  // two lights stand behind it: a white one on the left, the tool's own on the right
  float rimL=max(0.,dot(N,normalize(vec3(-.8,.5,-.75)))), rimR=max(0.,dot(N,normalize(vec3(.95,.22,-.5))));
  light+=ao*(vec3(.55)*rimL+uTint*(uKind>1.5?1.5:.6)*uTintPower*rimR);
  if(uKind>1.5)light+=ao*uTint*.10*uTintPower*max(0.,-N.z*.6+.4)*exp(-high*1.2);
  if(dot(uGlow,uGlow)>0.&&(m<12.5||m>13.5))light+=uGlow*seen(vW,N)*1.6;
  vec3 c=base*light;
  vec3 R=reflect(-V,N); float f=f0+(1.-f0)*.62*pow(1.-max(dot(N,V),0.),5.);
  vec3 kx=normalize(cross(vec3(0,1,0),uKey)), ky=cross(uKey,kx);
  float win=pane(R,uKey,kx,ky,vec2(.40,.40),gloss)*7.*uKeyPower*mix(.3,1.,sh);
  float side=pane(R,normalize(vec3(-.9,.35,.05)),vec3(0,1,0),normalize(vec3(.05,0.,.9)),vec2(1.1,.16),gloss)*3.2;
  float far=pane(R,normalize(vec3(.92,.25,-.35)),vec3(0,1,0),normalize(vec3(.35,0.,.92)),vec2(1.2,.2),gloss)*3.4;
  vec3 around=vec3(.10)*smoothstep(-.1,.7,R.y)+vec3(.02);
  c+=shine*f*ao*(vec3(win+side)+uTint*far*uTintPower+around*mix(1.,2.4,metal))*mix(vec3(1.),vec3(.95,.97,1.),metal);
  if(metal>.5){float top=m>14.5?.42:.6; c=top*(1.-exp(-c/top))*(m>14.5?brush:1.);} // metal shines without burning out
  o=vec4(min(c+lit,vec3(1.6)),uMirror>.5?high:1.);
}`;
const DEPTH = head + "void main(){}";
const FULL =
  head +
  "const vec2 k[3]=vec2[3](vec2(-1,-1),vec2(3,-1),vec2(-1,3)); out vec2 u; void main(){u=k[gl_VertexID]*.5+.5; gl_Position=vec4(k[gl_VertexID],.9999,1.);}";
// the room itself: every pixel looks along its own line at the floor, the wall or the front of the deck
const ROOM =
  LIGHT +
  `
in vec2 u; out vec4 o; uniform vec4 uLens; uniform vec2 uPitch, uPx; uniform sampler2D uDrop, uGlass; uniform vec4 uArea; uniform float uMirror, uEdge, uDim; uniform vec4 uQuiet;
void main(){
  vec2 h=u*2.-1.; h=(h-uLens.xy)/uLens.zw*${HALF.toFixed(6)};
  vec3 d=vec3(h.x,h.y*uPitch.y-uPitch.x,-h.y*uPitch.x-uPitch.y), e=uEye;
  if(uMirror>.5){e.y=2.*uFloor-e.y; d.y=-d.y; float t=(${WALL.toFixed(2)}-e.z)/d.z; vec3 w=e+d*t; o=vec4(wall(w,.03),max(0.,w.y-uFloor)); return;}
  float t=(uFloor-e.y)/d.y; vec3 w=e+d*t;
  float px=uPx.y*length(d)*t;
  if(d.y>=0.||w.z<${WALL.toFixed(2)}){t=(${WALL.toFixed(2)}-e.z)/d.z; w=e+d*t; vec3 c=wall(w,uPx.y*t); if(dot(uGlow,uGlow)>0.)c+=vec3(.052)*uGlow*seen(w,vec3(0,0,1))*17.; o=vec4(c*uDim,1.); return;}
  if(w.z>uEdge){
    // the front of the deck, with the light on its eased edge
    t=(uEdge-e.z)/d.z; w=e+d*t; float y=uFloor-w.y;
    float rim=1.-smoothstep(.0,.022,abs(y-.012));
    float x=w.x;
    vec3 c=vec3(.020,.0205,.022)*(1.+.5*exp(-x*x*.08))+rim*(vec3(.30)*exp(-(x+1.2)*(x+1.2)*.10)+.035+uGlow*.05);
    o=vec4(c,1.); return;
  }
  vec3 N=vec3(0,1,0), V=-normalize(d);
  // large dark plates, laid with a fine gap
  vec2 g=abs(fract(w.xz/vec2(2.6,2.6)+vec2(.5,.32))-.5)*2.6; float b=px/max(.15,V.y);
  float seam=1.-smoothstep(.004+b*.5,.010+b*1.1,g.y);
  float worn=cloud(w.xz*1.7)*.6+cloud(w.xz*5.3+7.)*.4;
  vec4 drop=vec4(0.); vec2 q=(w.xz-uArea.xy)/uArea.zw*.5+.5;
  if(all(greaterThan(q,vec2(0.)))&&all(lessThan(q,vec2(1.))))drop=texture(uDrop,q);
  float ao=1.-.86*clamp(drop.a,0.,1.);
  float sh=shade(w,N), n=uKey.y;
  float pool=exp(-dot((w.xz-vec2(.2,-.4))*vec2(.24,.30),(w.xz-vec2(.2,-.4))*vec2(.24,.30)));
  vec3 base=vec3(.043,.0438,.0465)*(.92+.16*worn);
  float near=w.z-(${WALL.toFixed(2)});
  vec3 light=vec3(.10*ao+.01)+1.75*uKeyPower*n*falloff(w)*sh*pool+uTint*uTintPower*(3.*exp(-near*1.8)*exp(-w.x*w.x*.18));
  if(dot(uGlow,uGlow)>0.)light+=uGlow*seen(w,N)*17.;
  vec3 c=base*light+drop.rgb*sh*uKeyPower*.055;
  // what the polished surface shows back: sharper near the thing's foot, softer higher up
  vec2 at=gl_FragCoord.xy*uPx.x/vec2(uLens.zw)*uLens.zw; at=u;
  float up=min(textureLod(uGlass,at,3.).a,1.4), dist=length(w-uEye);
  float r=clamp((.012+up*.085),.004,.12)*(.85+.3*worn);
  vec2 size=r/dist/${(2 * HALF).toFixed(6)}*uLens.zw*vec2(.62,1.25); vec3 back=vec3(0.);
  float lod=clamp(log2(max(1.,size.y*float(textureSize(uGlass,0).y)*.30)),0.,5.);
  for(int i=0;i<int(uLooks.z);i++)back+=textureLod(uGlass,at+disc(i,uLooks.z)*size,lod).rgb;
  back/=uLooks.z;
  float f=.045+.955*pow(1.-max(V.y,0.),4.6);
  c+=back*f*(.92+.16*worn)*(.22+.62*exp(-up*1.9));
  c*=1.-.26*seam;
  float quiet=smoothstep(uQuiet.x,uQuiet.y,u.y); // away from the light, the floor goes calm
  c=mix(vec3(.0125,.0127,.0137),c,mix(1.,quiet,uQuiet.z));
  o=vec4(c*uDim,1.);
}`;
const DROP_VS =
  head +
  ROT +
  `layout(location=0) in vec3 aP; layout(location=2) in vec4 aC; uniform vec4 uQ, uArea; uniform vec3 uAt; uniform float uSize, uFloor; out float h; out vec3 c;
void main(){vec3 p=rot(uQ,aP*uSize)+uAt; h=max(0.,p.y-uFloor); c=pow(aC.rgb,vec3(2.2)); gl_Position=vec4((p.xz-uArea.xy)/uArea.zw,clamp(h*.3,0.,1.)*2.-1.,1.);}`;
// From above an upright side is a sliver, and some drivers give wild numbers there, so both stay in bounds
const DROP_FS =
  head +
  "in float h; in vec3 c; out vec4 o; void main(){float d=clamp(h,0.,9.); o=vec4(clamp(c,0.,1.)*exp(-d*1.5),exp(-d*3.4));}";
const BLUR =
  head +
  "in vec2 u; out vec4 o; uniform sampler2D uT; uniform vec2 uD; void main(){vec4 s=vec4(0.);float w=0.; for(int i=-12;i<=12;i++){float g=exp(-float(i*i)/50.); s+=g*texture(uT,u+uD*float(i)); w+=g;} o=s/w;}";
const COPY =
  head +
  "in vec2 u; out vec4 o; uniform sampler2D uT; uniform float uMix; void main(){o=vec4(texture(uT,u).rgb,uMix);}";
const SHOW =
  head +
  `in vec2 u; out vec4 o; uniform sampler2D uT;
float hash(vec2 p){vec3 q=fract(vec3(p.xyx)*.1031); q+=dot(q,q.yzx+33.33); return fract((q.x+q.y)*q.z);}
void main(){
  vec3 c=max(texture(uT,u).rgb,0.); float k=.6, m=max(c.r,max(c.g,c.b)); if(m>k){vec3 each=mix(c,k+(1.-k)*(1.-exp(-(c-k)/(1.-k))),step(k,c)); float t=k+(1.-k)*(1.-exp(-(m-k)/(1.-k))); c=mix(c*t/m,each,.42);}
  c=mix(12.92*c,1.055*pow(c,vec3(1./2.4))-.055,step(.0031308,c));
  o=vec4(c+(hash(gl_FragCoord.xy)+hash(gl_FragCoord.xy+17.)-1.)/255.,1.); // keeps the dark smooth
}`;

const mat = {
  mul(a, b) {
    const o = new Float32Array(16);
    for (let c = 0; c < 4; c++)
      for (let r = 0; r < 4; r++)
        for (let k = 0; k < 4; k++) o[c * 4 + r] += a[k * 4 + r] * b[c * 4 + k];
    return o;
  },
  look(eye, x, y, z) {
    const d = (v) => -(v[0] * eye[0] + v[1] * eye[1] + v[2] * eye[2]);
    return new Float32Array([
      x[0],
      y[0],
      z[0],
      0,
      x[1],
      y[1],
      z[1],
      0,
      x[2],
      y[2],
      z[2],
      0,
      d(x),
      d(y),
      d(z),
      1,
    ]);
  },
};
const norm = (v) => {
  const l = Math.hypot(...v);
  return v.map((x) => x / l);
};
const cross = (a, b) => [
  a[1] * b[2] - a[2] * b[1],
  a[2] * b[0] - a[0] * b[2],
  a[0] * b[1] - a[1] * b[0],
];
const dot = (a, b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2];

const CORNERS = [0, 1, 2, 3, 4, 5, 6, 7].map((i) => [
  i & 1 ? 1 : -1,
  i & 2 ? 1 : -1,
  i & 4 ? 1 : -1,
]);
export async function picture(src) {
  const i = new Image();
  i.crossOrigin = "anonymous";
  i.src = src;
  await i.decode();
  return i;
}

export function stage(canvas, { tint, floor, still }) {
  const gl = canvas.getContext("webgl2", {
    alpha: false,
    antialias: false,
    depth: false,
    powerPreference: "high-performance",
    failIfMajorPerformanceCaveat: !still,
    preserveDrawingBuffer: !!still,
  });
  if (!gl) return null;
  const deep =
    gl.getExtension("EXT_color_buffer_float") || gl.getExtension("EXT_color_buffer_half_float");
  gl.getExtension("OES_texture_float_linear");
  const F = deep ? [gl.RGBA16F, gl.RGBA, gl.HALF_FLOAT] : [gl.RGBA8, gl.RGBA, gl.UNSIGNED_BYTE];
  const jobs = [];
  const program = (vs, fs) => {
    const p = gl.createProgram(),
      made = [
        [gl.VERTEX_SHADER, vs],
        [gl.FRAGMENT_SHADER, fs],
      ].map(([t, s]) => {
        const x = gl.createShader(t);
        gl.shaderSource(x, s);
        gl.compileShader(x);
        gl.attachShader(p, x);
        return x;
      });
    gl.linkProgram(p);
    const job = {
      p,
      u: {},
      ready() {
        if (!gl.getProgramParameter(p, gl.LINK_STATUS) && !gl.isContextLost())
          throw Error(made.map((x) => gl.getShaderInfoLog(x)).join() + gl.getProgramInfoLog(p));
        for (let i = 0; i < gl.getProgramParameter(p, gl.ACTIVE_UNIFORMS); i++) {
          const name = gl.getActiveUniform(p, i).name.replace("[0]", "");
          job.u[name] = gl.getUniformLocation(p, name);
        }
      },
    };
    jobs.push(job);
    return job;
  };
  const thing = program(VS, FS),
    depth = program(VS, DEPTH),
    room = program(FULL, ROOM),
    drop = program(DROP_VS, DROP_FS),
    blur = program(FULL, BLUR),
    copy = program(FULL, COPY),
    show = program(FULL, SHOW);
  jobs.forEach((j) => j.ready());
  const empty = gl.createVertexArray();
  const texture = (w, h, f, format, type, { data, mip } = {}) => {
    const t = gl.createTexture();
    gl.activeTexture(gl.TEXTURE9);
    gl.bindTexture(gl.TEXTURE_2D, t);
    if (data) gl.texImage2D(gl.TEXTURE_2D, 0, f, format, type, data);
    else gl.texImage2D(gl.TEXTURE_2D, 0, f, w, h, 0, format, type, null);
    gl.texParameteri(
      gl.TEXTURE_2D,
      gl.TEXTURE_MIN_FILTER,
      mip ? gl.LINEAR_MIPMAP_LINEAR : gl.LINEAR,
    );
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.LINEAR);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
    return t;
  };
  const target = (t, at = gl.COLOR_ATTACHMENT0) => {
    const f = gl.createFramebuffer();
    gl.bindFramebuffer(gl.FRAMEBUFFER, f);
    if (t) gl.framebufferTexture2D(gl.FRAMEBUFFER, at, gl.TEXTURE_2D, t, 0);
    return f;
  };
  const store = (f, w, h, at, samples = 0) => {
    const r = gl.createRenderbuffer();
    gl.bindRenderbuffer(gl.RENDERBUFFER, r);
    if (samples) gl.renderbufferStorageMultisample(gl.RENDERBUFFER, samples, f, w, h);
    else gl.renderbufferStorage(gl.RENDERBUFFER, f, w, h);
    gl.framebufferRenderbuffer(gl.FRAMEBUFFER, at, gl.RENDERBUFFER, r);
    return r;
  };
  const bind = (unit, t, sampler = null) => {
    gl.activeTexture(gl.TEXTURE0 + unit);
    gl.bindTexture(gl.TEXTURE_2D, t);
    gl.bindSampler(unit, sampler);
  };

  // the key light's view of things, read two ways: how near, and yes or no
  const K = 2048,
    near = texture(K, K, gl.DEPTH_COMPONENT32F, gl.DEPTH_COMPONENT, gl.FLOAT),
    nearF = target(near, gl.DEPTH_ATTACHMENT);
  gl.drawBuffers([gl.NONE]);
  const ask = (cmp) => {
    const s = gl.createSampler();
    for (const [k, v] of [
      [gl.TEXTURE_MIN_FILTER, cmp ? gl.LINEAR : gl.NEAREST],
      [gl.TEXTURE_MAG_FILTER, cmp ? gl.LINEAR : gl.NEAREST],
      [gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE],
      [gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE],
    ])
      gl.samplerParameteri(s, k, v);
    if (cmp) gl.samplerParameteri(s, gl.TEXTURE_COMPARE_MODE, gl.COMPARE_REF_TO_TEXTURE);
    return s;
  };
  const yes = ask(true),
    how = ask(false);
  const DW = 512,
    dropA = texture(DW, DW, ...F),
    dropAF = target(dropA);
  store(gl.DEPTH_COMPONENT16, DW, DW, gl.DEPTH_ATTACHMENT);
  const dropB = texture(DW, DW, ...F),
    dropBF = target(dropB);
  const black = texture(1, 1, gl.RGBA8, gl.RGBA, gl.UNSIGNED_BYTE);

  const things = {};
  const upload = (b) => {
    const m = b.mesh,
      loose = m.loose;
    if (!b.vao) {
      b.vao = gl.createVertexArray();
      b.buffers = [0, 1, 2, 3, 4].map(() => gl.createBuffer());
    }
    gl.bindVertexArray(b.vao);
    const put = (i, data, size, type, unit, stride = 0) => {
      gl.bindBuffer(gl.ARRAY_BUFFER, b.buffers[i]);
      gl.bufferData(gl.ARRAY_BUFFER, data, b.moves ? gl.DYNAMIC_DRAW : gl.STATIC_DRAW);
      gl.enableVertexAttribArray(i);
      gl.vertexAttribPointer(i, size, type, unit, stride, 0);
    };
    put(0, m.P, 3, loose ? gl.FLOAT : gl.SHORT, !loose, loose ? 0 : 8);
    put(1, m.N, 3, loose ? gl.FLOAT : gl.SHORT, !loose, loose ? 0 : 8);
    put(2, m.C, 4, gl.UNSIGNED_BYTE, true);
    if (m.U) put(3, m.U, 2, loose ? gl.FLOAT : gl.UNSIGNED_SHORT, !loose);
    gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER, b.buffers[4]);
    gl.bufferData(gl.ELEMENT_ARRAY_BUFFER, m.I, b.moves ? gl.DYNAMIC_DRAW : gl.STATIC_DRAW);
    gl.bindVertexArray(null);
    // a few outermost points say how low the thing hangs, and its box what it can shade
    const p = m.pos,
      rim = (b.rim = []);
    b.lo = [1e9, 1e9, 1e9];
    b.hi = [-1e9, -1e9, -1e9];
    for (let i = 0; i < p.length; i++) {
      const k = i % 3;
      if (p[i] < b.lo[k]) b.lo[k] = p[i];
      if (p[i] > b.hi[k]) b.hi[k] = p[i];
    }
    if (b.rolls)
      for (let i = 0; i < 200; i++) {
        const y = 1 - (2 * (i + 0.5)) / 200,
          r = Math.sqrt(1 - y * y),
          d = [r * Math.cos(i * 2.399963), y, r * Math.sin(i * 2.399963)];
        let best = -1e9,
          k = 0;
        for (let j = 0; j < p.length; j += 3) {
          const v = p[j] * d[0] + p[j + 1] * d[1] + p[j + 2] * d[2];
          if (v > best) {
            best = v;
            k = j;
          }
        }
        rim.push([p[k], p[k + 1], p[k + 2]]);
      }
  };
  const paint = (data, old, flip) => {
    gl.pixelStorei(gl.UNPACK_FLIP_Y_WEBGL, !!flip);
    let t = old;
    if (t) {
      gl.activeTexture(gl.TEXTURE9);
      gl.bindSampler(9, null);
      gl.bindTexture(gl.TEXTURE_2D, t);
      gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, gl.RGBA, gl.UNSIGNED_BYTE, data);
    } else t = texture(0, 0, gl.RGBA, gl.RGBA, gl.UNSIGNED_BYTE, { data, mip: true });
    gl.pixelStorei(gl.UNPACK_FLIP_Y_WEBGL, false);
    gl.generateMipmap(gl.TEXTURE_2D);
    const fine = gl.getExtension("EXT_texture_filter_anisotropic");
    if (fine && !old) gl.texParameteri(gl.TEXTURE_2D, fine.TEXTURE_MAX_ANISOTROPY_EXT, 8);
    return t;
  };

  let W = 0,
    H = 0,
    css = [1, 1],
    lens = [0, 0, 1, 1],
    view,
    big,
    bigF,
    flat,
    flatF,
    acc,
    accF,
    glass,
    glassF,
    trash = [];
  let limit = still ? 1e9 : 3.4e6,
    samples = Math.min(4, gl.getParameter(gl.MAX_SAMPLES)),
    sum = 0,
    frame = 0,
    slow = 0,
    few = false;
  const api = {
    floor,
    things,
    light: 0,
    glow: [0, 0, 0],
    pane: null,
    edge: 1e6,
    power: 1,
    tint: 1,
    dim: 1,
    quiet: [0, 0, 0, 0],
    add(name, b) {
      things[name] = Object.assign({ q: [0, 0, 0, 1], at: [0, 0, 0], size: 1, kind: 0 }, b);
      const x = things[name];
      upload(x);
      if (b.ao) x.aoT = paint(b.ao, null, true);
      if (b.label) x.labelT = paint(b.label);
      return x;
    },
    remake(name, mesh) {
      things[name].mesh = mesh;
      things[name].moves = true;
      upload(things[name]);
      sum = -1;
    },
    label(name, data) {
      const b = things[name];
      b.labelT = paint(data, b.labelT);
    },
    low: (b, q = b.q) => Math.min(...b.rim.map((p) => turn(q, p)[1])) * b.size,
    // canvas size, and the square around the thing: its middle and side, in page pixels
    fit(w, h, x, y, s) {
      let k = still || Math.min(Math.max(devicePixelRatio || 1, 1.6), 2);
      k = Math.min(k, Math.sqrt(limit / (w * h)));
      lens = [(2 * x) / w - 1, 1 - (2 * y) / h, s / w, s / h];
      css = [w, h, x, y, s];
      const f = 1 / HALF,
        n = 1,
        m = 60;
      const p = new Float32Array([
        f,
        0,
        0,
        0,
        0,
        f,
        0,
        0,
        0,
        0,
        (m + n) / (n - m),
        -1,
        0,
        0,
        (2 * m * n) / (n - m),
        0,
      ]);
      const shift = new Float32Array([
        lens[2],
        0,
        0,
        0,
        0,
        lens[3],
        0,
        0,
        0,
        0,
        1,
        0,
        lens[0],
        lens[1],
        0,
        1,
      ]);
      view = mat.mul(shift, mat.mul(p, mat.look(EYE_AT, [1, 0, 0], [0, C, -S], [0, S, C])));
      const nw = Math.round(w * k),
        nh = Math.round(h * k);
      if (nw === W && nh === H) return;
      W = canvas.width = nw;
      H = canvas.height = nh;
      for (const t of trash) gl[`delete${t.constructor.name.slice(5)}`](t);
      bigF = target();
      big = store(F[0], W, H, gl.COLOR_ATTACHMENT0, samples);
      const bd = store(gl.DEPTH_COMPONENT24, W, H, gl.DEPTH_ATTACHMENT, samples);
      flat = texture(W, H, ...F);
      flatF = target(flat);
      acc = texture(W, H, ...F);
      accF = target(acc);
      const gw = W >> 1,
        gh = H >> 1;
      glass = texture(gw, gh, ...F, { mip: true });
      glassF = target(glass);
      const gd = store(gl.DEPTH_COMPONENT24, gw, gh, gl.DEPTH_ATTACHMENT);
      trash = [bigF, big, bd, flat, flatF, acc, accF, glass, glassF, gd];
    },
    // the point on the floor under a point on the page, and how large one unit is there
    ground(x, y, up = 0) {
      const hx = ((x - css[2]) / css[4]) * 2 * HALF,
        hy = (-(y - css[3]) / css[4]) * 2 * HALF;
      const d = [hx, hy * C - S, -hy * S - C],
        t = (floor + up - EYE_AT[1]) / d[1];
      return { at: EYE_AT.map((v, i) => v + d[i] * t), unit: css[4] / 2 / HALF / t };
    },
    // where a point in the room is on the page
    page(p) {
      const o = [0, 1, 3].map(
        (r) => view[r] * p[0] + view[4 + r] * p[1] + view[8 + r] * p[2] + view[12 + r],
      );
      return [((o[0] / o[2]) * 0.5 + 0.5) * css[0], (0.5 - (o[1] / o[2]) * 0.5) * css[1]];
    },
    // a new shape starts the picture over, so nothing of the old one shines through
    // more: 0 draws afresh, 1 adds to the picture for finer shadows, 2 lets the old one fade
    draw(more = 0) {
      if (gl.isContextLost() || !W) return;
      const list = Object.values(things).filter((b) => !b.hidden);
      const n = more === 1 ? ++sum : (sum = 0);
      frame = more ? frame + 1 : 0;
      const spin = frame * 2.399963 * 1.618,
        jit = more
          ? [(((frame * 0.7548776662) % 1) - 0.5) * 1.0, (((frame * 0.569840291) % 1) - 0.5) * 1.0]
          : [0, 0];
      const see = view.slice();
      if (more)
        for (let c = 0; c < 4; c++) {
          see[c * 4] += ((jit[0] * 2) / W) * see[c * 4 + 3];
          see[c * 4 + 1] += ((jit[1] * 2) / H) * see[c * 4 + 3];
        }
      const l = api.light,
        key = norm([-0.72 + l * 0.5, 0.92 - l * 0.16, 0.62 + l * 0.28]);
      // the key light looks at everything that can throw a shadow
      const z = key,
        x = norm(cross([0, 1, 0], z)),
        y = cross(z, x),
        lo = [1e9, 1e9, 1e9],
        hi = [-1e9, -1e9, -1e9],
        fl = [1e9, 1e9],
        fh = [-1e9, -1e9];
      for (const b of list)
        for (const c of CORNERS) {
          const p = turn(
            b.q,
            c.map((s, i) => (s > 0 ? b.hi[i] : b.lo[i]) * b.size),
          ).map((v, i) => v + b.at[i]);
          [x, y, z].forEach((a, i) => {
            const v = dot(a, p);
            lo[i] = Math.min(lo[i], v);
            hi[i] = Math.max(hi[i], v);
          });
          fl[0] = Math.min(fl[0], p[0]);
          fl[1] = Math.min(fl[1], p[2]);
          fh[0] = Math.max(fh[0], p[0]);
          fh[1] = Math.max(fh[1], p[2]);
        }
      for (let i = 0; i < 2; i++) {
        lo[i] -= 0.5;
        hi[i] += 0.5;
      }
      lo[2] -= 4;
      hi[2] += 0.1;
      const e = [0, 1, 2].map((i) => hi[i] - lo[i]),
        sun = mat.mul(
          new Float32Array([
            2 / e[0],
            0,
            0,
            0,
            0,
            2 / e[1],
            0,
            0,
            0,
            0,
            -2 / e[2],
            0,
            -(hi[0] + lo[0]) / e[0],
            -(hi[1] + lo[1]) / e[1],
            (hi[2] + lo[2]) / e[2],
            1,
          ]),
          mat.look([0, 0, 0], x, y, z),
        );
      const area = [
        (fl[0] + fh[0]) / 2,
        (fl[1] + fh[1]) / 2,
        (fh[0] - fl[0]) / 2 + 0.5,
        (fh[1] - fl[1]) / 2 + 0.5,
      ];
      const use = ({ p, u }, extra = {}) => {
        gl.useProgram(p);
        const set = {
          uView: see,
          uSun: sun,
          uEye: EYE_AT,
          uKey: key,
          uTint: tint,
          uGlow: api.glow,
          uSunSize: e,
          uPane: api.pane?.flat() || new Float32Array(12),
          uSpin: spin,
          uLooks: few ? [6, 10, 8] : [14, 30, 20],
          uKeyPower: api.power,
          uTintPower: api.tint,
          uFloor: floor,
          uMirror: 0,
          uArea: area,
          uShade: 0,
          uBlock: 1,
          uDrop: 2,
          uGlass: 3,
          uAO: 4,
          uLabel: 5,
          uLens: [lens[0] + (jit[0] * 2) / W, lens[1] + (jit[1] * 2) / H, lens[2], lens[3]],
          uPitch: [S, C],
          uPx: [1 / W, (HALF * 2) / (lens[3] * H)],
          uEdge: api.edge,
          uDim: api.dim,
          uQuiet: api.quiet,
          ...extra,
        };
        for (const k in set) {
          const at = u[k],
            v = set[k];
          if (at === undefined) continue;
          if (v.length === undefined) {
            if (["uShade", "uBlock", "uDrop", "uGlass", "uAO", "uLabel", "uT"].includes(k))
              gl.uniform1i(at, v);
            else gl.uniform1f(at, v);
          } else if (k === "uView" || k === "uSun") gl.uniformMatrix4fv(at, false, v);
          else if (k === "uPane") gl.uniform3fv(at, v);
          else gl[`uniform${v.length}fv`](at, v);
        }
        return u;
      };
      const each = (u, textured) => {
        for (const b of list) {
          gl.uniform4fv(u.uQ, b.q);
          gl.uniform3fv(u.uAt, b.at);
          gl.uniform1f(u.uSize, b.size);
          if (textured) {
            bind(4, b.aoT || black);
            bind(5, b.labelT || black);
            gl.uniform1f(u.uKind, b.kind);
            gl.uniform1f(u.uHasAO, b.aoT ? 1 : 0);
          }
          gl.bindVertexArray(b.vao);
          gl.drawElements(gl.TRIANGLES, b.mesh.i, gl.UNSIGNED_SHORT, 0);
        }
      };
      const quad = () => {
        gl.bindVertexArray(empty);
        gl.drawArrays(gl.TRIANGLES, 0, 3);
      };
      const into = (f, w, h) => {
        gl.bindFramebuffer(gl.FRAMEBUFFER, f);
        gl.viewport(0, 0, w, h);
      };
      for (let i = 0; i < 6; i++) bind(i, black);
      gl.disable(gl.BLEND);
      gl.enable(gl.DEPTH_TEST);
      gl.depthFunc(gl.LEQUAL);
      gl.clearColor(0, 0, 0, 0);
      into(nearF, K, K);
      gl.clear(gl.DEPTH_BUFFER_BIT);
      gl.enable(gl.POLYGON_OFFSET_FILL);
      gl.polygonOffset(1.5, 2);
      each(use(depth, { uView: sun }));
      gl.disable(gl.POLYGON_OFFSET_FILL);
      into(dropAF, DW, DW);
      gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT);
      each(use(drop));
      gl.disable(gl.DEPTH_TEST);
      for (const [f, t, d] of [
        [dropBF, dropA, [0.0085 / area[2], 0]],
        [dropAF, dropB, [0, 0.0085 / area[3]]],
      ]) {
        into(f, DW, DW);
        bind(6, t);
        use(blur, { uT: 6, uD: d });
        gl.uniform1i(blur.u.uT, 6);
        quad();
      }
      // the room as the floor sees it
      gl.enable(gl.DEPTH_TEST);
      into(glassF, W >> 1, H >> 1);
      gl.clear(gl.DEPTH_BUFFER_BIT);
      bind(0, near, yes);
      bind(1, near, how);
      bind(2, dropA);
      use(room, { uMirror: 1 });
      gl.depthMask(false);
      quad();
      gl.depthMask(true);
      each(use(thing, { uMirror: 1 }), true);
      bind(3, glass);
      gl.generateMipmap(gl.TEXTURE_2D);
      // the picture
      into(bigF, W, H);
      gl.clear(gl.DEPTH_BUFFER_BIT);
      use(room);
      gl.depthMask(false);
      quad();
      gl.depthMask(true);
      each(use(thing), true);
      gl.bindFramebuffer(gl.READ_FRAMEBUFFER, bigF);
      gl.bindFramebuffer(gl.DRAW_FRAMEBUFFER, flatF);
      gl.blitFramebuffer(0, 0, W, H, 0, 0, W, H, gl.COLOR_BUFFER_BIT, gl.NEAREST);
      gl.disable(gl.DEPTH_TEST);
      const a = more === 1 ? 1 / (n + 1) : more === 2 ? 0.3 : 1;
      into(accF, W, H);
      bind(6, flat);
      gl.enable(gl.BLEND);
      gl.blendFunc(gl.SRC_ALPHA, gl.ONE_MINUS_SRC_ALPHA);
      use(copy, { uT: 6, uMix: a });
      quad();
      gl.disable(gl.BLEND);
      into(null, W, H);
      bind(6, acc);
      use(show, { uT: 6 });
      quad();
    },
    middle: () => [css[2], css[3]],
    get settled() {
      return sum >= (few ? 7 : 23);
    },
    // How long one picture takes, in milliseconds
    async time() {
      const begin = performance.now();
      api.draw();
      const done = gl.fenceSync(gl.SYNC_GPU_COMMANDS_COMPLETE, 0);
      gl.flush();
      while (!gl.isContextLost() && performance.now() - begin < 900) {
        const now = gl.clientWaitSync(done, 0, 0);
        if (now === gl.ALREADY_SIGNALED || now === gl.CONDITION_SATISFIED) break;
        await new Promise((r) => setTimeout(r, 2));
      }
      gl.deleteSync(done);
      return performance.now() - begin;
    },
    // Fewer points and fewer looks per point
    ease(by = 0.5) {
      few = true;
      slow = 0;
      limit = Math.max(2.2e5, W * H * by);
    },
    // When a machine can't keep up: true once the picture has been made easier, and `tired` when that didn't help
    pace(ms) {
      slow = ms > 26 ? slow + (ms > 200 ? 3 : 1) : Math.max(0, slow - 0.5);
      if (slow <= (ms > 60 ? 5 : 14)) return false;
      if (few && W * H < 2.6e5) {
        api.tired = ms > 70;
        slow = 0;
        return false;
      }
      api.ease(Math.max(0.2, Math.min(0.6, 30 / ms)));
      return true;
    },
    end() {
      gl.getExtension("WEBGL_lose_context")?.loseContext();
    },
  };
  return api;
}
