// GPU regression for GLD index fixup. See tests/card/README.md.
import static org.lwjgl.glfw.GLFW.*;
import static org.lwjgl.opengl.GL41C.*;
import org.lwjgl.BufferUtils;
import org.lwjgl.opengl.GL;

public final class GLIndexCheck {
    private static final int W = 16, H = 16, N = W * H, STEP = 2048;
    private static final int[] GROUPS = {1, 2, 63, 64, 65, 68, 128, 134};

    private static void attach(int program, int type, String body) {
        int shader = glCreateShader(type);
        glShaderSource(shader, "#version 410 core\n" + body);
        glCompileShader(shader);
        if (glGetShaderi(shader, GL_COMPILE_STATUS) == 0)
            throw new AssertionError(glGetShaderInfoLog(shader));
        glAttachShader(program, shader);
        glDeleteShader(shader);
    }

    private static void check() {
        int program = glCreateProgram();
        attach(program, GL_VERTEX_SHADER, "layout(location=0) in vec2 pos; void main(){gl_Position=vec4(pos,0,1);}");
        attach(program, GL_FRAGMENT_SHADER, "out vec4 c; void main(){c=vec4(1);}");
        glLinkProgram(program);
        if (glGetProgrami(program, GL_LINK_STATUS) == 0) throw new AssertionError(glGetProgramInfoLog(program));
        glUseProgram(program);
        glBindFramebuffer(GL_FRAMEBUFFER, glGenFramebuffers());
        int tex = glGenTextures();
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, W, H, 0, GL_RGBA, GL_UNSIGNED_BYTE, 0L);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) throw new AssertionError("FBO");
        glBindVertexArray(glGenVertexArrays());
        var vertices = BufferUtils.createFloatBuffer(N * 6);
        var indices = BufferUtils.createByteBuffer(N * STEP);
        int[] count = new int[N], offset = new int[N], type = new int[N];
        for (int i = 0; i < N; i++) {
            float x = (i % W) * (2f / W) - 1, y = (i / W) * (2f / H) - 1;
            vertices.put(x).put(y).put(x + 3f / W).put(y).put(x).put(y + 3f / H);
            // Only the final triangle is visible. Losing a partial group leaves a black pixel.
            count[i] = GROUPS[i / 3 % GROUPS.length] * 3;
            type[i] = i % 3 == 2 ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT;
            offset[i] = i * STEP + (i % 3 == 1 ? 2 : 0);
            for (int k = 0; k < 3; k++) {
                int j = count[i] - 3 + k;
                if (type[i] == GL_UNSIGNED_INT) indices.putInt(offset[i] + 4 * j, 3 * i + k);
                else indices.putShort(offset[i] + 2 * j, (short) (3 * i + k));
            }
        }
        glBindBuffer(GL_ARRAY_BUFFER, glGenBuffers());
        // Keep the triangles at the end of a mid-sized GLD import. A partial upload must
        // update the GPU copy without disturbing the triangles on either side.
        int base = 128 * 1024 - vertices.position() * Float.BYTES;
        glBufferData(GL_ARRAY_BUFFER, 128 * 1024L, GL_STATIC_DRAW);
        glBufferSubData(GL_ARRAY_BUFFER, base, vertices.flip());
        glVertexAttribPointer(0, 2, GL_FLOAT, false, 0, (long) base);
        glEnableVertexAttribArray(0);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, glGenBuffers());
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, indices, GL_STATIC_DRAW);
        glViewport(0, 0, W, H);
        var pixels = BufferUtils.createByteBuffer(N * 4);
        int moved = N / 2;
        int offsetBytes = base + moved * 6 * Float.BYTES;
        for (int pass = 0; pass < 4; pass++) {
            if (pass == 2) glBufferSubData(GL_ARRAY_BUFFER, offsetBytes, new float[6]);
            if (pass == 3) {
                // Restore the lost triangle with a GL copy and verify CPU visibility too.
                var triangle = vertices.slice(moved * 6, 6);
                glBindBuffer(GL_COPY_READ_BUFFER, glGenBuffers());
                glBufferData(GL_COPY_READ_BUFFER, triangle, GL_STATIC_DRAW);
                glCopyBufferSubData(GL_COPY_READ_BUFFER, GL_ARRAY_BUFFER, 0L, offsetBytes, 6 * Float.BYTES);
                var restored = BufferUtils.createFloatBuffer(6);
                glGetBufferSubData(GL_ARRAY_BUFFER, offsetBytes, restored);
                if (!restored.equals(triangle)) throw new AssertionError("GL copy not visible to CPU");
            }
            glClear(GL_COLOR_BUFFER_BIT);
            int parity = pass == 1 ? 1 : 0;
            // In the last pass keep each index format bound across a long run of
            // short, exact and partial groups before changing alignment or format.
            // Each run draws disjoint pixels, so the expected image stays the same.
            int runs = pass == 3 ? 3 : 1;
            for (int run = 0; run < runs; run++) {
                for (int i = parity; i < N; i += 2) {
                    if (runs > 1 && i % 3 != run) continue;
                    glDrawElements(GL_TRIANGLES, count[i], type[i], (long) offset[i]);
                }
            }
            glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
            int err = glGetError();
            if (err != GL_NO_ERROR) throw new AssertionError("GL error " + err);
            for (int i = 0; i < N; i++) {
                int red = pixels.get(4 * i) & 255;
                boolean visible = (i & 1) == parity && !(pass == 2 && i == moved);
                if (red != (visible ? 255 : 0))
                    throw new AssertionError("pass " + pass + " pixel " + i + " got " + red + " offset " + offset[i]);
            }
        }
    }

    // Keep the 16x16 target from check(). Change the interleaved buffer and the
    // sampled image independently, leaving the middle attribute fixed on some draws.
    private static void checkBindings() {
        int program = glCreateProgram();
        attach(program, GL_VERTEX_SHADER, "layout(location=0) in vec2 pos; layout(location=1) in float g; " +
            "layout(location=2) in float b; out vec2 gb; void main(){gl_Position=vec4(pos,0,1);gb=vec2(g,b);}");
        attach(program, GL_FRAGMENT_SHADER, "uniform sampler2D img; in vec2 gb; out vec4 c; " +
            "void main(){c=vec4(texture(img,vec2(0.5)).r,gb,1);}");
        glLinkProgram(program);
        if (glGetProgrami(program, GL_LINK_STATUS) == 0) throw new AssertionError(glGetProgramInfoLog(program));
        glUseProgram(program);
        glBindVertexArray(glGenVertexArrays());
        for (int j = 0; j < 3; j++) glEnableVertexAttribArray(j);
        int[] tex = {glGenTextures(), glGenTextures()}, vbo = {glGenBuffers(), glGenBuffers()};
        for (int j = 0; j < 2; j++) {
            glBindTexture(GL_TEXTURE_2D, tex[j]);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, new int[]{j * 255});
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            var vertices = BufferUtils.createFloatBuffer(N * 12);
            for (int i = 0; i < N; i++) {
                float x = i % W * (2f / W) - 1, y = i / W * (2f / H) - 1;
                vertices.put(x).put(y).put(i / 255f).put(j);
                vertices.put(x + 3f/W).put(y).put(i / 255f).put(j);
                vertices.put(x).put(y + 3f/H).put(i / 255f).put(j);
            }
            glBindBuffer(GL_ARRAY_BUFFER, vbo[j]);
            glBufferData(GL_ARRAY_BUFFER, vertices.flip(), GL_STATIC_DRAW);
        }
        glClear(GL_COLOR_BUFFER_BIT);
        for (int i = 0; i < N; i++) {
            glBindTexture(GL_TEXTURE_2D, tex[i / 7 % 2]);
            glBindBuffer(GL_ARRAY_BUFFER, vbo[i / 3 % 2]);
            glVertexAttribPointer(0, 2, GL_FLOAT, false, 16, 48L * i);
            // Change only the backing of the blue attribute, keeping the same
            // stride and relative offset. The next draw can be interleaved again.
            if (i % 5 == 4) glBindBuffer(GL_ARRAY_BUFFER, vbo[1 - i / 3 % 2]);
            glVertexAttribPointer(2, 1, GL_FLOAT, false, 16, 48L * i + 12);
            if (i % 2 == 0) glVertexAttribPointer(1, 1, GL_FLOAT, false, 16, 48L * i + 8);
            glDrawArrays(GL_TRIANGLES, 0, 3);
        }
        var pixels = BufferUtils.createByteBuffer(N * 4);
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
        if (glGetError() != GL_NO_ERROR) throw new AssertionError("binding error");
        for (int i = 0; i < N; i++) {
            int r = pixels.get(4*i) & 255, g = pixels.get(4*i+1) & 255, b = pixels.get(4*i+2) & 255;
            int blue = i % 5 == 4 ? 1 - i / 3 % 2 : i / 3 % 2;
            if (r != (i / 7 % 2) * 255 || g != (i & ~1) || b != blue * 255 || pixels.get(4*i+3) != -1)
                throw new AssertionError("stale binding at pixel " + i + ": " + r + "," + g + "," + b);
        }
    }

    // Many draws consume different prefixes of one index buffer. Only the last
    // triangle reaches the target pixel. Its flat value identifies the provoking
    // vertex even when a wrong rotation would leave the same triangle coverage.
    private static void checkPrefixes() {
        int program = glCreateProgram();
        attach(program, GL_VERTEX_SHADER,
            "layout(std140) uniform Draw { ivec4 d; }; flat out float key; " +
            "void main(){int t=gl_VertexID/3, k=gl_VertexID%3; key=float(k+1)/3.;" +
            "vec2 p=vec2(d.xy)+vec2(k==1?1.5:0.,k==2?1.5:0.);" +
            "gl_Position=t==d.z?vec4(p/8.-1.,0.,1.):vec4(2.,2.,0.,1.);}");
        attach(program, GL_FRAGMENT_SHADER,
            "layout(std140) uniform Tint { ivec4 color; }; flat in float key; out vec4 c; " +
            "void main(){c=vec4(key,float(color.x)/255.,0.,1.);}");
        glLinkProgram(program);
        if (glGetProgrami(program, GL_LINK_STATUS) == 0) throw new AssertionError(glGetProgramInfoLog(program));
        glUseProgram(program);
        glUniformBlockBinding(program, glGetUniformBlockIndex(program, "Draw"), 0);
        glUniformBlockBinding(program, glGetUniformBlockIndex(program, "Tint"), 1);
        glBindVertexArray(glGenVertexArrays());
        int stride = Math.max(256, glGetInteger(GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT));
        int ubo = glGenBuffers();
        int[] counts = {66, 128, 514, 130, 68, 256, 64, 1024, 6, 3, 7};
        var params = BufferUtils.createByteBuffer(2*N*stride);
        for (int i = 0; i < N; i++) {
            params.putInt(i*stride, i%W).putInt(i*stride+4, i/W).putInt(i*stride+8, counts[i%counts.length]-1);
            params.putInt((i+N)*stride, i);
        }
        glBindBuffer(GL_UNIFORM_BUFFER, ubo);
        glBufferData(GL_UNIFORM_BUFFER, params, GL_STATIC_DRAW);
        int other = glGenBuffers();
        for (int i = 0; i < N; i++) params.putInt((i+N)*stride, 255-i);
        glBindBuffer(GL_UNIFORM_BUFFER, other);
        glBufferData(GL_UNIFORM_BUFFER, params, GL_STATIC_DRAW);
        for (int size : new int[]{2,4}) {
            int span = 1024*3*size;
            var data = BufferUtils.createByteBuffer(2*span);
            for (int part = 0; part < 2; part++) for (int j = 0; j < 1024*3; j++) {
                int value = 3*(j/3) + (j+part)%3;
                if (size==2) data.putShort((short)value); else data.putInt(value);
            }
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, glGenBuffers());
            glBufferData(GL_ELEMENT_ARRAY_BUFFER, data.flip(), GL_STATIC_DRAW);
            glClear(GL_COLOR_BUFFER_BIT);
            for (int i = 0; i < N; i++) {
                glBindBufferRange(GL_UNIFORM_BUFFER, 0, ubo, (long)i*stride, 16);
                // Bind a different object at the same offset, then return to
                // the first. Other groups only change the vertex-stage offset.
                glBindBufferRange(GL_UNIFORM_BUFFER, 1, i%13 == 1 ? other : ubo, (long)(N+i/3)*stride, 16);
                glDrawElements(GL_TRIANGLES, 3*counts[i%counts.length], size==2?GL_UNSIGNED_SHORT:GL_UNSIGNED_INT,
                               (long)(i/17%2)*span);
            }
            var pixels = BufferUtils.createByteBuffer(N*4);
            glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
            if (glGetError() != GL_NO_ERROR) throw new AssertionError("prefix error");
            for (int i = 0; i < N; i++) {
                int red = pixels.get(4*i)&255, green = pixels.get(4*i+1)&255;
                if (red != (i/17%2 == 0 ? 255 : 85) || green != (i%13 == 1 ? 255 - i/3 : i/3))
                    throw new AssertionError("prefix width " + size + " pixel " + i + " got " + red + "," + green);
            }
        }
    }

    // Mapped GLD writes go through didModifyRange. Verify GPU-visible bytes (a CPU
    // read of the mapped buffer alone can just return its original host copy).
    private static void checkUploads() {
        int program = glCreateProgram();
        attach(program, GL_VERTEX_SHADER,
            "layout(location=0) in vec4 rgba; flat out vec4 v; void main(){v=rgba;" +
            "vec2 p=vec2(gl_VertexID%16,gl_VertexID/16)+.5; gl_Position=vec4(p/8.-1.,0.,1.);}");
        attach(program, GL_FRAGMENT_SHADER, "flat in vec4 v; out vec4 c; void main(){c=v;}");
        glLinkProgram(program);
        if (glGetProgrami(program, GL_LINK_STATUS) == 0) throw new AssertionError(glGetProgramInfoLog(program));
        glUseProgram(program);
        glBindVertexArray(glGenVertexArrays());
        glEnableVertexAttribArray(0);
        int[] buffers = {glGenBuffers(), glGenBuffers()};
        var expected = new byte[2][4*N];
        var pixels = BufferUtils.createByteBuffer(4*N);
        int base = 128 * 1024 - 4*N;
        for (int buffer : buffers) {
            glBindBuffer(GL_ARRAY_BUFFER, buffer);
            glBufferData(GL_ARRAY_BUFFER, BufferUtils.createByteBuffer(base+4*N), GL_STATIC_DRAW);
        }
        glFinish();
        for (int pass = 0; pass < 4; pass++) {
            if (pass == 3) {
                // Two writes exactly fill the maximum inline Vulkan update. The
                // next (disjoint) update must not drop or overwrite its tail.
                glBindBuffer(GL_ARRAY_BUFFER, buffers[0]);
                for (int part = 2; part <= 3; part++) {
                    var map = glMapBufferRange(GL_ARRAY_BUFFER, part*32768L, 32768,
                        GL_MAP_WRITE_BIT | GL_MAP_UNSYNCHRONIZED_BIT);
                    if (map == null) throw new AssertionError("large map");
                    while (map.hasRemaining()) map.put((byte)(0x30 + part));
                    if (!glUnmapBuffer(GL_ARRAY_BUFFER)) throw new AssertionError("large unmap");
                }
                java.util.Arrays.fill(expected[0], (byte)0x33);
            }
            // Adjacent writes, overlap in both directions, a hole, an unaligned
            // fallback, then enough disjoint ranges to cross a batch boundary.
            for (int i = 0; i < 56; i++) {
                int off = switch (i) { case 0 -> 32; case 1 -> 64; case 2 -> 48;
                    case 3 -> 16; case 4 -> 103; default -> 128 + (i-5)*16; };
                int len = i < 4 ? 32 : i == 4 ? 3 : 8;
                int b = i < 5 ? pass%2 : i%2;
                if (i == 9) off = 132; // partially overwrite i=5 after other buffers/ranges
                glBindBuffer(GL_ARRAY_BUFFER, buffers[b]);
                var map = glMapBufferRange(GL_ARRAY_BUFFER, base+off, len, GL_MAP_WRITE_BIT | GL_MAP_UNSYNCHRONIZED_BIT);
                if (map == null) throw new AssertionError("map");
                for (int j = 0; j < len; j++) map.put(expected[b][off+j] = (byte)(pass*73+i*17+j+1));
                if (!glUnmapBuffer(GL_ARRAY_BUFFER)) throw new AssertionError("unmap");
            }
            for (int b = 0; b < 2; b++) {
                glBindBuffer(GL_ARRAY_BUFFER, buffers[b]);
                glVertexAttribPointer(0, 4, GL_UNSIGNED_BYTE, true, 4, (long)base);
                glClear(GL_COLOR_BUFFER_BIT);
                glDrawArrays(GL_POINTS, 0, N);
                glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
                if (glGetError() != GL_NO_ERROR) throw new AssertionError("mapped upload error");
                for (int j = 0; j < 4*N; j++) if (pixels.get(j) != expected[b][j])
                    throw new AssertionError("upload pass " + pass + " buffer " + b + " byte " + j +
                        " expected " + (expected[b][j]&255) + " got " + (pixels.get(j)&255));
            }
        }
    }

    public static void main(String[] args) {
        if (!glfwInit()) throw new AssertionError("glfwInit");
        try {
            glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
            glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
            glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 1);
            glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
            glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
            long win = glfwCreateWindow(W, H, "GL index check", 0, 0);
            if (win == 0) throw new AssertionError("Cannot create OpenGL context");
            glfwMakeContextCurrent(win);
            GL.createCapabilities();
            System.out.println("PID=" + ProcessHandle.current().pid() + " GPU=" + glGetString(GL_RENDERER));
            check(); // The first pass establishes that GLD reports CPU modifications.
            check(); // Subsequent VBO and index imports can now have device-local copies.
            checkBindings();
            checkPrefixes();
            checkUploads();
            System.out.println("PASS: 16/32-bit indices, unaligned offsets, partial groups, mapped VBO updates and readback");
        } finally {
            glfwTerminate();
        }
    }
}
