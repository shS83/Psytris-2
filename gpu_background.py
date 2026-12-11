"""GPU plasma for the Python edition, with a transparent CPU fallback.

The standalone GL context renders to an offscreen framebuffer. Reading RGB
back keeps Pygame's existing opaque canvas and additive blending identical.
No OpenGL window or changes to fullscreen handling are needed.
"""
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

class GPUBackground:
    def __init__(self):
        self.ctx = self.program = self.vao = self.fbo = None
        self.size = None
        if os.environ.get("PSYTRIS_CPU_BACKGROUND") == "1":
            print("Psytris: CPU background requested", file=sys.stderr)
            return
        try:
            import moderngl
            # EGL supports headless rendering on Linux, including Wayland.
            # The default backend supports Windows and X11.
            backends = ("egl", None) if sys.platform.startswith("linux") else (None,)
            errors = []
            for backend in backends:
                try:
                    kwargs = {"backend": backend} if backend else {}
                    self.ctx = moderngl.create_standalone_context(require=330, **kwargs)
                    break
                except Exception as exc:
                    errors.append(str(exc))
            if self.ctx is None:
                raise RuntimeError("; ".join(errors))
            self.program = self.ctx.program(vertex_shader=VERT, fragment_shader=FRAG)
            self.vao = self.ctx.vertex_array(self.program, [])
            print("Psytris GPU plasma:", self.ctx.info.get("GL_RENDERER", "unknown"))
        except Exception as exc:
            self.close()
            print(f"Psytris: GPU unavailable, CPU fallback: {exc}", file=sys.stderr)

    def draw(self, target, time, intensity):
        if self.ctx is None:
            return False
        try:
            size = target.get_size()
            if size != self.size:
                if self.fbo is not None:
                    self.fbo.release()
                self.fbo = self.ctx.simple_framebuffer(size, components=4)
                self.size = size
            self.fbo.use()
            self.ctx.viewport = (0, 0, *size)
            self.program["resolution"].value = size
            self.program["time"].value = time
            self.program["intensity"].value = intensity
            self.vao.render(vertices=3)
            pixels = self.fbo.read(components=3, alignment=1)
            surface = pg.image.frombuffer(pixels, size, "RGB")
            target.blit(surface, (0, 0))
            return True
        except Exception as exc:
            self.close()
            print(f"Psytris: GPU render failed, CPU fallback: {exc}", file=sys.stderr)
            return False

    def close(self):
        for name in ("fbo", "vao", "program", "ctx"):
            resource = getattr(self, name)
            if resource is not None:
                try:
                    resource.release()
                except Exception:
                    pass
                setattr(self, name, None)
        self.size = None
