"""GPU plasma and presentation using the SDL window OpenGL context."""
import os
import sys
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
in vec2 uv;
out vec4 frag;
vec3 hsv(float h, float s, float v) {
    vec3 rgb = clamp(abs(mod(h*6.0+vec3(0.0,4.0,2.0),6.0)-3.0)-1.0,0.0,1.0);
    return v*mix(vec3(1.0),rgb,s);
}
void main() {
    // The FBO rows are read bottom-first into a top-first Pygame buffer.
    vec2 p=(uv-.5)*resolution/resolution.y;
    float radius=length(p);
    float angle=radius>0.000001?atan(p.y,p.x):0.0;
    float value=sin(p.x*18.0+time*1.9)
        +sin(p.y*21.0-time*1.45)
        +sin((p.x+p.y)*15.0+time*1.2)
        +sin(radius*47.0-time*4.2+angle*3.0);
    float hue=fract(value*.052+radius*.35+time*.035);
    float brightness=clamp(.16+(value+4.0)*.055*intensity,.08,.58);
    frag=vec4(hsv(hue,.88,brightness),1.0);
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

class GPUBackground:
    def __init__(self, size, fullscreen=False):
        self.ctx = self.program = self.vao = self.fbo = None
        self.present_program = self.present_vao = self.texture = None
        self.size = size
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
