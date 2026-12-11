"""GPU plasma and presentation using the SDL window OpenGL context."""
import os
import sys
import random
import pygame as pg

VERT = """#version 330
out vec2 uv;
void main() {
    vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    uv = p;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
"""
FRAG = """#version 330
uniform vec2 resolution;
uniform float time;
uniform float intensity;
uniform int shape_from;
uniform int shape_to;
uniform int transition_mode;
uniform int palette_from;
uniform int palette_to;
uniform float progress;
in vec2 uv;
out vec4 frag;
const float PI=3.14159265359;
vec2 rotate(vec2 p,float a){
    float c=cos(a),s=sin(a);
    return mat2(c,s,-s,c)*p;
}
// Continuous coordinate warps: all modes fill the screen, including corners.
vec2 shape(int mode,vec2 p,float t){
    float r=length(p);
    float a=r>0.000001?atan(p.y,p.x):0.0;
    float phase=a+t*.18;
    if(mode==1){ // five-point star
        float star=1.0+.30*cos(5.0*phase)+.10*cos(10.0*phase);
        return p*star+vec2(.035*sin(p.y*9.0+t*.7),.035*cos(p.x*9.0-t*.6));
    }
    if(mode==2){ // six-petal flower
        float petal=1.0+.30*cos(6.0*phase)+.08*sin(r*15.0-t*.7);
        return rotate(p*petal,.15*sin(r*7.0-t*.4));
    }
    if(mode==3){ // crystal diamond: rounded L1 metric
        vec2 q=rotate(p,t*.12);
        float diamond=(abs(q.x)+abs(q.y))/max(r,.0001);
        return q*mix(1.0,diamond,.85);
    }
    if(mode==4){ // vortex
        return rotate(p,1.9*exp(-r*1.7)+r*2.7+t*.23);
    }
    if(mode==5){ // wave lattice
        vec2 q=rotate(p,.22*sin(t*.23));
        return q+.065*vec2(sin(q.y*13.0+t*1.1),sin(q.x*13.0-t*.9));
    }
    return p;
}
vec3 neon(float x){
    // Cyclic saturated anchors; no green/brown or grey interpolation.
    float h=fract(x)*6.0;
    int i=int(floor(h));
    float f=smoothstep(0.0,1.0,fract(h));
    vec3 a,b;
    if(i==0){a=vec3(.48,.025,1);b=vec3(1,.015,.64);}
    else if(i==1){a=vec3(1,.015,.64);b=vec3(1,.24,.015);}
    else if(i==2){a=vec3(1,.24,.015);b=vec3(1,.91,.025);}
    else if(i==3){a=vec3(1,.91,.025);b=vec3(0,.91,1);}
    else if(i==4){a=vec3(0,.91,1);b=vec3(.045,.18,1);}
    else{a=vec3(.045,.18,1);b=vec3(.48,.025,1);}
    // Route yellow-to-cyan through a luminous pale cyan instead of muddy green.
    vec3 c=(i==3)?(f<.5?mix(a,vec3(.9,1,1),f*2.0):mix(vec3(.9,1,1),b,f*2.0)):mix(a,b,f);
    return c/max(max(c.r,c.g),max(c.b,.001));
}
vec3 palette(int mode,float hue){
    if(mode==0) return neon(hue);
    // Two-tone neon waves, routed through bright intermediate hues
    // rather than straight RGB mixes of complementary colours.
    float f=.5+.5*cos(hue*2.0*PI);
    vec3 a,b,bridge;
    if(mode==1){ // neon green / neon orange
        a=vec3(.20,1,.025); b=vec3(1,.32,.015); bridge=vec3(1,.94,.025);
    }else if(mode==2){ // neon green / purple
        a=vec3(.20,1,.025); b=vec3(.65,.015,1); bridge=vec3(.025,.85,1);
    }else{ // purple / neon orange
        a=vec3(.65,.015,1); b=vec3(1,.32,.015); bridge=vec3(1,.025,.48);
    }
    vec3 c=f<.5?mix(a,bridge,smoothstep(0.0,.5,f)):mix(bridge,b,smoothstep(.5,1.0,f));
    return c/max(max(c.r,c.g),max(c.b,.001));
}
void main(){
    vec2 p=(uv-.5)*resolution/resolution.y;
    float r=length(p);
    float rn=r/(.5*length(resolution)/resolution.y);
    float a=r>0.000001?atan(p.y,p.x):0.0;
    float t=time;
    float q=clamp(progress,0.0,1.0);
    float m=smoothstep(0.0,1.0,q);
    vec2 pos=p;
    if(q>0.0 && q<1.0){
        float env=sin(PI*q);
        if(transition_mode==1){
            m=smoothstep(rn-.16,rn+.16,m*1.32-.16);
            pos*=1.0-.12*env;
        }else if(transition_mode==2){
            pos=rotate(p,env*.85);
            pos*=1.0+.10*env;
        }else if(transition_mode==3){
            float wave=.13*sin(r*24.0-q*11.0+a*2.0);
            m=smoothstep(0.0,1.0,clamp(q+env*wave,0.0,1.0));
            pos*=1.0+.09*env*sin(r*19.0-q*8.0);
        }
    }
    vec2 w=shape(shape_from,pos,t);
    if(shape_from!=shape_to && q>0.0)
        w=mix(w,shape(shape_to,pos,t),m);
    float radius=length(w);
    float angle=radius>0.000001?atan(w.y,w.x):0.0;
    float value=sin(w.x*18.0+t*1.9)
        +sin(w.y*21.0-t*1.45)
        +sin((w.x+w.y)*15.0+t*1.2)
        +sin(radius*47.0-t*4.2+angle*3.0);
    float band=clamp((value+4.0)/8.0,0.0,1.0);
    float hue=value*.10+radius*.38+t*.065;
    float brightness=clamp((.26+.54*pow(band,.85))*intensity,.26,.88);
    vec3 color=palette(palette_from,hue);
    if(palette_from!=palette_to && q>0.0){
        vec3 next_color=palette(palette_to,hue);
        color=mix(color,next_color,m);
        color/=max(max(color.r,color.g),max(color.b,.001));
    }
    color*=brightness;
    frag=vec4(color,1.0);
}
"""

PRESENT = """#version 330
uniform sampler2D canvas;
uniform vec2 offset;
uniform vec2 canvas_size;
in vec2 uv;
out vec4 frag;
void main(){
    vec2 p=vec2(uv.x,1.0-uv.y)-offset/canvas_size;
    if(any(lessThan(p,vec2(0)))||any(greaterThan(p,vec2(1)))) {
        frag=vec4(0,0,0,1); return;
    }
    frag=vec4(texture(canvas,p).rgb,1);
}
"""

# Each cycle has a unique shape and transition; seeded for reproducibility.
class MorphSequence:
    def __init__(self):
        self.rng = random.Random(73129)
        self.current = 0
        self.next = self.rng.choice([1, 2, 3, 4, 5])
        self.mode = self.rng.randrange(4)
        self.palette_current = 0
        self.palette_next = self.rng.choice([1, 2, 3])
        self.start = 0.0
        self.hold = self.rng.uniform(10.0, 20.0)
        self.duration = self.rng.uniform(2.5, 4.0)

    def state(self, time):
        if time < self.start:
            self.__init__()
        while time >= self.start + self.hold + self.duration:
            self.start += self.hold + self.duration
            self.current = self.next
            self.palette_current = self.palette_next
            self.palette_next = self.rng.choice([i for i in range(4) if i != self.palette_current])
            self.next = self.rng.choice([i for i in range(6) if i != self.current])
            self.mode = self.rng.choice([i for i in range(4) if i != self.mode])
            self.hold = self.rng.uniform(10.0, 20.0)
            self.duration = self.rng.uniform(2.5, 4.0)
        progress = max(0.0, min(1.0, (time-self.start-self.hold)/self.duration))
        return self.current, self.next, self.mode, progress, self.palette_current, self.palette_next


class GPUBackground:
    def __init__(self, size, fullscreen=False):
        self.ctx = self.program = self.vao = self.fbo = None
        self.present_program = self.present_vao = self.texture = None
        self.size = size
        self.morph = MorphSequence()
        self.screen = None
        flags = pg.FULLSCREEN if fullscreen else 0
        if os.environ.get("PSYTRIS_CPU_BACKGROUND") != "1":
            try:
                import moderngl
                pg.display.gl_set_attribute(pg.GL_CONTEXT_MAJOR_VERSION, 3)
                pg.display.gl_set_attribute(pg.GL_CONTEXT_MINOR_VERSION, 3)
                pg.display.gl_set_attribute(pg.GL_CONTEXT_PROFILE_MASK, pg.GL_CONTEXT_PROFILE_CORE)
                self.screen = pg.display.set_mode(size, flags | pg.OPENGL | pg.DOUBLEBUF)
                self.ctx = moderngl.create_context(require=330)
                self.program = self.ctx.program(vertex_shader=VERT, fragment_shader=FRAG)
                self.vao = self.ctx.vertex_array(self.program, [])
                self.fbo = self.ctx.simple_framebuffer(size, components=4)
                self.present_program = self.ctx.program(vertex_shader=VERT, fragment_shader=PRESENT)
                self.present_vao = self.ctx.vertex_array(self.present_program, [])
                self.texture = self.ctx.texture(size, 3)
                self.texture.filter = (moderngl.LINEAR, moderngl.LINEAR)
                self.present_program["canvas"].value = 0
                print("Psytris GPU plasma:", self.ctx.info.get("GL_RENDERER", "unknown"), flush=True)
                return
            except Exception as exc:
                self.close()
                print(f"Psytris: GPU unavailable, CPU fallback: {exc}", file=sys.stderr, flush=True)
        self.screen = pg.display.set_mode(size, flags)

    def draw(self, target, time, intensity):
        if self.ctx is None:
            return False
        self.fbo.use()
        self.ctx.viewport = (0, 0, *self.size)
        self.program["resolution"].value = self.size
        self.program["time"].value = time
        self.program["intensity"].value = intensity
        current, next_shape, mode, progress, palette_current, palette_next = self.morph.state(time)
        self.program["palette_from"].value = palette_current
        self.program["palette_to"].value = palette_next
        self.program["shape_from"].value = current
        self.program["shape_to"].value = next_shape
        self.program["transition_mode"].value = mode
        self.program["progress"].value = progress
        self.vao.render(vertices=3)
        pixels = self.fbo.read(components=3, alignment=1)
        target.blit(pg.image.frombuffer(pixels, self.size, "RGB"), (0, 0))
        return True

    def present(self, target, offset):
        if self.ctx is None:
            self.screen.fill((0, 0, 0))
            self.screen.blit(target, offset)
        else:
            self.texture.write(pg.image.tobytes(target, "RGB"), alignment=1)
            self.ctx.screen.use()
            w, h = pg.display.get_window_size()
            # ModernGL's default framebuffer size accounts for high DPI.
            fw, fh = self.ctx.screen.size
            self.ctx.viewport = (0, 0, fw or w, fh or h)
            self.texture.use(0)
            self.present_program["offset"].value = offset
            self.present_program["canvas_size"].value = self.size
            self.present_vao.render(vertices=3)
        pg.display.flip()

    def close(self):
        for name in ("texture", "present_vao", "present_program", "fbo", "vao", "program", "ctx"):
            resource = getattr(self, name)
            if resource is not None:
                try:
                    resource.release()
                except Exception:
                    pass
                setattr(self, name, None)
