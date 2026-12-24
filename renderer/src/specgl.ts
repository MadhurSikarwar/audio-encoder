/** Draws a decibel matrix (one texture row per time column) with its frequency axis and colour mapped on the GPU. */
const VERT = `#version 300 es
void main() { vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2); gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0); }`;

// Colour runs from the well through iron blue and rosewood to brass and skin, so louder is always lighter.
const FRAG = `#version 300 es
precision highp float; precision highp sampler2D;
uniform sampler2D data; uniform vec2 size; uniform vec4 time; uniform vec4 freq; uniform vec2 range; uniform float ring; uniform vec2 clip; out vec4 color;
vec3 ramp(float t) {
  const vec3 c0 = vec3(0.055, 0.063, 0.071), c1 = vec3(0.118, 0.204, 0.290), c2 = vec3(0.475, 0.196, 0.235), c3 = vec3(0.839, 0.545, 0.243), c4 = vec3(0.961, 0.925, 0.820);
  t = clamp(t, 0.0, 1.0) * 4.0;
  return t < 1.0 ? mix(c0, c1, t) : t < 2.0 ? mix(c1, c2, t - 1.0) : t < 3.0 ? mix(c2, c3, t - 2.0) : mix(c3, c4, t - 3.0);
}
float hz(float y) { return freq.w > 0.5 ? freq.x * pow(freq.y / freq.x, y) : mix(freq.x, freq.y, y); }
void main() {
  vec2 p = gl_FragCoord.xy / size; vec2 dims = vec2(textureSize(data, 0));
  if (p.x < clip.x || p.x > clip.y) { color = vec4(0.055, 0.063, 0.071, 1.0); return; }
  float col = (time.x + p.x * time.y - time.z) / time.w;
  if (ring < 0.0 && (col < -0.5 || col > dims.y - 0.5)) { color = vec4(0.055, 0.063, 0.071, 1.0); return; }
  float v = ring < 0.0 ? (col + 0.5) / dims.y : fract((col + 0.5 + ring) / dims.y);
  float half_ = 0.5 / size.y, a = hz(p.y - half_) * freq.z, b = hz(p.y + half_) * freq.z, db = -200.0;
  // A pixel that spans several bins shows the loudest one, so thin partials do not vanish.
  int n = int(clamp(ceil(b - a), 1.0, 24.0));
  for (int i = 0; i < n; i++) { float k = n == 1 ? (a + b) * 0.5 : mix(a, b, (float(i) + 0.5) / float(n)); db = max(db, texture(data, vec2((k + 0.5) / dims.x, v)).r); }
  color = vec4(ramp((db - range.x) / (range.y - range.x)), 1.0);
}`;

export interface SpecView { start: number; span: number; from: number; perCol: number; low: number; high: number; binsPerHz: number; log: boolean; min: number; max: number; ring: number; clip: [number, number] }

export class SpecRenderer {
  private gl: WebGL2RenderingContext; private at: Record<string, WebGLUniformLocation | null> = {}; readonly maxSize: number; private tex: WebGLTexture;
  constructor(readonly canvas: HTMLCanvasElement) {
    const gl = canvas.getContext('webgl2', { alpha: false, antialias: false, preserveDrawingBuffer: true }); if (!gl) throw new Error('WebGL 2 is not available, so the spectrogram cannot be drawn');
    this.gl = gl; this.maxSize = gl.getParameter(gl.MAX_TEXTURE_SIZE) as number; const p = gl.createProgram()!;
    for (const [type, src] of [[gl.VERTEX_SHADER, VERT], [gl.FRAGMENT_SHADER, FRAG]] as const) { const s = gl.createShader(type)!; gl.shaderSource(s, src); gl.compileShader(s); if (!gl.getShaderParameter(s, gl.COMPILE_STATUS)) throw new Error(gl.getShaderInfoLog(s) ?? 'Shader error'); gl.attachShader(p, s); }
    gl.linkProgram(p); if (!gl.getProgramParameter(p, gl.LINK_STATUS)) throw new Error(gl.getProgramInfoLog(p) ?? 'Shader link error'); gl.useProgram(p); gl.bindVertexArray(gl.createVertexArray());
    for (const u of ['size', 'time', 'freq', 'range', 'ring', 'clip']) this.at[u] = gl.getUniformLocation(p, u);
    this.tex = gl.createTexture()!; gl.bindTexture(gl.TEXTURE_2D, this.tex); gl.pixelStorei(gl.UNPACK_ALIGNMENT, 1);
    for (const [k, v] of [[gl.TEXTURE_MIN_FILTER, gl.LINEAR], [gl.TEXTURE_MAG_FILTER, gl.LINEAR], [gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE]] as const) gl.texParameteri(gl.TEXTURE_2D, k, v);
  }
  upload(data: Uint16Array | null, bins: number, cols: number, ring = false): void { const { gl } = this; gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, ring ? gl.REPEAT : gl.CLAMP_TO_EDGE); gl.texImage2D(gl.TEXTURE_2D, 0, gl.R16F, bins, cols, 0, gl.RED, gl.HALF_FLOAT, data); }
  /** Replaces one time column of a ring texture. */
  column(i: number, db: Float32Array): void { const { gl } = this; gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, i, db.length, 1, gl.RED, gl.FLOAT, db); }
  resize(w: number, h: number): void { const W = Math.max(1, Math.round(w * devicePixelRatio)), H = Math.max(1, Math.round(h * devicePixelRatio)), c = this.canvas; if (c.width !== W || c.height !== H) { c.width = W; c.height = H; } }
  release(): void { this.gl.getExtension('WEBGL_lose_context')?.loseContext(); }
  clear(): void { const { gl } = this; gl.viewport(0, 0, this.canvas.width, this.canvas.height); gl.clearColor(0.055, 0.063, 0.071, 1); gl.clear(gl.COLOR_BUFFER_BIT); }
  draw(v: SpecView): void {
    const { gl, at } = this, { width: w, height: h } = this.canvas; gl.viewport(0, 0, w, h); gl.uniform2f(at.size, w, h); gl.uniform4f(at.time, v.start, v.span, v.from, v.perCol); gl.uniform4f(at.freq, v.low, v.high, v.binsPerHz, v.log ? 1 : 0);
    gl.uniform2f(at.range, v.min, v.max); gl.uniform1f(at.ring, v.ring); gl.uniform2f(at.clip, v.clip[0], v.clip[1]); gl.drawArrays(gl.TRIANGLES, 0, 3);
  }
}

const F32 = new Float32Array(1), U32 = new Uint32Array(F32.buffer);
export const fromHalf = (h: number): number => { const s = h & 0x8000 ? -1 : 1, e = (h >> 10) & 31, m = h & 1023; if (!e) return s * m * 2 ** -24; if (e === 31) return m ? NaN : s * Infinity; U32[0] = ((e + 112) << 23) | (m << 13); return s * F32[0]; };
