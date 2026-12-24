// volume_slice_viewer.cpp
// Build (example):
//   g++ volume_slice_viewer.cpp -O2 -std=c++17 -Ipath/to/glad/include -Ipath/to/glfw/include \
//       path/to/glad/src/glad.c -Lpath/to/glfw/lib -lglfw -lopengl32 -o viewer.exe
//
// Requirements:
//   - You already have GLFW + GLAD set up.
//   - OpenGL 3.3 core.
//
// What this does:
//   - Uploads an NxNxN float volume as a 3D texture (GL_R32F)
//   - Renders a slice plane through the volume
//   - Mouse wheel scroll: move the slicer forward/back (clamped to edges)
//   - Hold LEFT mouse and drag: rotate the cube/slice
//   - Up/Down arrows: zoom in/out

#include <glad/glad.h>
#include <GLFW/glfw3.h>

#include <vector>
#include <iostream>
#include <cmath>
#include <algorithm>
#include <random>

#include <Eigen/SparseCore>
#include "Spectra/SymEigsSolver.h"
#include "Spectra/MatOp/SparseSymMatProd.h"
// ----------------------------- User setting -----------------------------
static const int N = 100; // <-- define the width of the data as N (NxNxN)
float3 electron1 = make_float3(0.5f, 0.0f, 0.5f);
float3 electron2 = make_float3(-0.5f, 0.0f, -0.5f);

// ----------------------------- Minimal math -----------------------------
// Small, enough-for-this-file 4x4 matrix utilities (column-major, OpenGL style).
struct Mat4 {
    float m[16]; // column-major: m[col*4 + row]
};

static Mat4 mat4_identity() {
    Mat4 A{};
    A.m[0] = A.m[5] = A.m[10] = A.m[15] = 1.0f;
    return A;
}

static Mat4 mat4_mul(const Mat4& A, const Mat4& B) {
    Mat4 R{};
    for (int c = 0; c < 4; ++c) {
        for (int r = 0; r < 4; ++r) {
            R.m[c*4 + r] =
                A.m[0*4 + r] * B.m[c*4 + 0] +
                A.m[1*4 + r] * B.m[c*4 + 1] +
                A.m[2*4 + r] * B.m[c*4 + 2] +
                A.m[3*4 + r] * B.m[c*4 + 3];
        }
    }
    return R;
}

static Mat4 mat4_translate(float x, float y, float z) {
    Mat4 T = mat4_identity();
    T.m[12] = x;
    T.m[13] = y;
    T.m[14] = z;
    return T;
}

static Mat4 mat4_rotate_x(float a) {
    Mat4 R = mat4_identity();
    float c = std::cos(a), s = std::sin(a);
    R.m[5]  = c;  R.m[9]  = -s;
    R.m[6]  = s;  R.m[10] = c;
    return R;
}

static Mat4 mat4_rotate_y(float a) {
    Mat4 R = mat4_identity();
    float c = std::cos(a), s = std::sin(a);
    R.m[0]  = c;  R.m[8]  = s;
    R.m[2]  = -s; R.m[10] = c;
    return R;
}

static Mat4 mat4_perspective(float fovyRadians, float aspect, float zNear, float zFar) {
    Mat4 P{};
    float f = 1.0f / std::tan(fovyRadians * 0.5f);
    P.m[0]  = f / aspect;
    P.m[5]  = f;
    P.m[10] = (zFar + zNear) / (zNear - zFar);
    P.m[11] = -1.0f;
    P.m[14] = (2.0f * zFar * zNear) / (zNear - zFar);
    return P;
}

// ----------------------------- Global state -----------------------------
static int   gWinW = 1100;
static int   gWinH = 800;

static bool  gDragging = false;
static double gLastX = 0.0, gLastY = 0.0;

static float gYaw   = 0.3f;  // rotation around Y
static float gPitch = -0.2f; // rotation around X

// Slice position in [0,1]. We sample voxel centers by mapping to (k + 0.5)/N.
static float gSlice = 0.5f;

// Camera
static float gCamDist = 2.2f;  // bigger = further away
static float gFovDeg  = 45.0f;

static GLuint gProg = 0;
static GLuint gVAO = 0, gVBO = 0;
static GLuint gVolTex = 0;

double solve_ground_state(const Eigen::SparseMatrix<double>& H,
                          Eigen::VectorXd& psi)
{
    Spectra::SparseSymMatProd<double> op(H);

    const int k = 1;      // number of eigenpairs
    const int m = 80;     // Krylov subspace size (50–200 typical)

    Spectra::SymEigsSolver<Spectra::SparseSymMatProd<double>> eigs(op, k, m);
    eigs.init();

    int nconv = eigs.compute(Spectra::SortRule::SmallestAlge,
                             /*maxit=*/1000,
                             /*tol=*/1e-8);

    if(eigs.info() != Spectra::CompInfo::Successful || nconv < 1)
        throw std::runtime_error("Spectra failed to converge");

    psi = eigs.eigenvectors().col(0);
    return eigs.eigenvalues()[0];
}

// ----------------------------- Your volume data -----------------------------
// THIS is where you put your NxNxN vector.
// It is global so you can edit it from the main loop (or anywhere).
static std::vector<float> gCube;
static float gMaxVal = 1.0f;

static inline size_t idx3(int x, int y, int z) {
    // x fastest, then y, then z
    return (size_t)z * (size_t)N * (size_t)N + (size_t)y * (size_t)N + (size_t)x;
}

static void computeMaxVal() {
    double m = 0.0;
    for (double v : gCube) m = std::max(m, v); //dampen
    gMaxVal = (m > 0.0f) ? m : 1.0f;
}

// Upload full volume (call this if you changed gCube a lot)
static void uploadVolume3DTextureFull() {
    computeMaxVal();

    glBindTexture(GL_TEXTURE_3D, gVolTex);
    glTexImage3D(GL_TEXTURE_3D, 0, GL_R32F, N, N, N, 0, GL_RED, GL_FLOAT, gCube.data());
    glBindTexture(GL_TEXTURE_3D, 0);
}

// Upload a sub-box update if you changed only part of gCube (optional)
static void uploadVolume3DTextureSubBox(int x0, int y0, int z0, int w, int h, int d) {
    // This assumes your sub-box is stored contiguously in a temporary buffer.
    // For simplicity, not implemented here. Easiest is: call uploadVolume3DTextureFull().
    (void)x0; (void)y0; (void)z0; (void)w; (void)h; (void)d;
}

// ----------------------------- Shaders -----------------------------
static GLuint compileShader(GLenum type, const char* src) {
    GLuint sh = glCreateShader(type);
    glShaderSource(sh, 1, &src, nullptr);
    glCompileShader(sh);

    GLint ok = 0;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        GLint len = 0;
        glGetShaderiv(sh, GL_INFO_LOG_LENGTH, &len);
        std::vector<char> log((size_t)len + 1);
        glGetShaderInfoLog(sh, len, nullptr, log.data());
        std::cerr << "Shader compile error:\n" << log.data() << "\n";
        glDeleteShader(sh);
        return 0;
    }
    return sh;
}

static GLuint linkProgram(GLuint vs, GLuint fs) {
    GLuint p = glCreateProgram();
    glAttachShader(p, vs);
    glAttachShader(p, fs);
    glLinkProgram(p);

    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        GLint len = 0;
        glGetProgramiv(p, GL_INFO_LOG_LENGTH, &len);
        std::vector<char> log((size_t)len + 1);
        glGetProgramInfoLog(p, len, nullptr, log.data());
        std::cerr << "Program link error:\n" << log.data() << "\n";
        glDeleteProgram(p);
        return 0;
    }
    return p;
}

static const char* kVS = R"GLSL(
#version 330 core
layout(location=0) in vec2 aUV01; // corners in [0,1]x[0,1]

uniform mat4 uMVP;
uniform float uSlice; // [0,1]

out vec3 vTex; // 3D texture coord in [0,1]

void main() {
    // Slice plane in "volume local space":
    // Object cube spans [-0.5, +0.5] in x,y,z.
    // UV gives x,y; uSlice gives z.
    vec3 p = vec3(aUV01.x - 0.5, aUV01.y - 0.5, uSlice - 0.5);

    // Pass texture coords: sample directly in [0,1]
    vTex = vec3(aUV01, uSlice);

    gl_Position = uMVP * vec4(p, 1.0);
}
)GLSL";

static const char* kFS = R"GLSL(
#version 330 core
in vec3 vTex;
out vec4 FragColor;

uniform sampler3D uVolume;
uniform float uMaxVal;

void main() {
    float v = texture(uVolume, vTex).r;            // value >= 0
    float g = clamp(v / max(uMaxVal, 1e-20), 0.0, 1.0);

    // Optional contrast tweak (uncomment if everything looks too dark):
    // g = pow(g, 0.5);

    FragColor = vec4(g, g, g, 1.0);
}
)GLSL";

// ----------------------------- Input callbacks -----------------------------
static void resetCallback() {

    std::cout << "1 pressed\n";
    // auto waveF = [&](float r, float theta, float phi, float aB, float aB3) {
    //     return 1.0/3.14159265/aB3*exp(-2*r/aB);
    // };
    
    float aB = 0.529f;
    float aB3 = aB * aB * aB;
    //float rF = 4;

    const int ni = N - 2;          // 98 interior points per axis
    const int n  = ni * ni * ni;    // 98^3

    const double h = 2.0 / N;
    auto idx_to_ijk = [=](int p, int& ix, int& iy, int& iz)
    {
        ix = p / (ni * ni);
        iy = (p / ni) % ni;
        iz = p % ni;
    };

    auto ijk_to_idx = [=](int ix, int iy, int iz)
    {
        return (ix * ni + iy) * ni + iz;
    };
    auto idx_to_xyz = [=](int p)
    {
        int ix = p / (ni * ni);
        int iy = (p / ni) % ni;
        int iz = p % ni;

        // map interior-local -> full grid index (1..N2-2)
        int ii = ix + 1;
        int jj = iy + 1;
        int kk = iz + 1;

        double x = -1.0 + ii * h;
        double y = -1.0 + jj * h;
        double z = -1.0 + kk * h;

        return make_float3(x, y, z);
    };
    std::vector<Eigen::Triplet<double>> trips;
    trips.reserve(n * 7);

    const double kin_diag = 3.0 / (h * h);
    const double kin_off  = -1.0 / (2.0 * h * h);

    for (int p = 0; p < n; p++)
    {
        int ix, iy, iz;
        idx_to_ijk(p, ix, iy, iz);

        // compute coordinates (for V only)
        float3 cor = idx_to_xyz(p);

        float dx = cor.x - electron1.x;
        float dy = cor.y - electron1.y;
        float dz = cor.z - electron1.z;

        float dx2 = cor.x - electron2.x;
        float dy2 = cor.y - electron2.y;
        float dz2 = cor.z - electron2.z;

        double V =
            -2.5 / sqrt((double)dx2*dx2 + (double)dy2*dy2 + (double)dz2*dz2 + 1e-6)
            -2.5 / sqrt((double)dx*dx + (double)dy*dy + (double)dz*dz + 1e-6);

        trips.emplace_back(p, p, kin_diag + V);

        // +x neighbor (ix+1)
        if (ix + 1 < ni) {
            int q = ijk_to_idx(ix + 1, iy, iz);
            trips.emplace_back(p, q, kin_off);
            trips.emplace_back(q, p, kin_off);
        }
        // +y neighbor
        if (iy + 1 < ni) {
            int q = ijk_to_idx(ix, iy + 1, iz);
            trips.emplace_back(p, q, kin_off);
            trips.emplace_back(q, p, kin_off);
        }
        // +z neighbor
        if (iz + 1 < ni) {
            int q = ijk_to_idx(ix, iy, iz + 1);
            trips.emplace_back(p, q, kin_off);
            trips.emplace_back(q, p, kin_off);
        }
    }

    Eigen::SparseMatrix<double> H(n, n);
    H.setFromTriplets(trips.begin(), trips.end());
    H.makeCompressed();

    Eigen::VectorXd psi;
    double E0 = solve_ground_state(H, psi);
    std::cout << "E0 = " << E0 << "\n";

    double h3 = (double)h * h * h;
    double norm = std::sqrt(psi.squaredNorm() * h3);
    psi /= norm;

    std::vector<float> psi_full(N * N * N, 0.0);

    auto full_idx = [=](int i, int j, int k) {
        return (i * N + j) * N + k;
    };

    for (int ix = 0; ix < ni; ix++)
    for (int iy = 0; iy < ni; iy++)
    for (int iz = 0; iz < ni; iz++)
    {
        int p = (ix * ni + iy) * ni + iz;

        // shift to full-grid coordinates (1..N2-2)
        int i = ix + 1;
        int j = iy + 1;
        int k = iz + 1;

        double v = psi[p];
        psi_full[ full_idx(i, j, k) ] = (float) v * v;
    }
    gCube = psi_full;
}
static void framebuffer_size_callback(GLFWwindow*, int w, int h) {
    gWinW = std::max(1, w);
    gWinH = std::max(1, h);
    glViewport(0, 0, gWinW, gWinH);
}

static void mouse_button_callback(GLFWwindow* window, int button, int action, int /*mods*/) {
    if (button == GLFW_MOUSE_BUTTON_LEFT) {
        if (action == GLFW_PRESS) {
            gDragging = true;
            glfwGetCursorPos(window, &gLastX, &gLastY);
        } else if (action == GLFW_RELEASE) {
            gDragging = false;
        }
    }
}

static void cursor_pos_callback(GLFWwindow* /*window*/, double x, double y) {
    if (!gDragging) return;

    double dx = x - gLastX;
    double dy = y - gLastY;
    gLastX = x;
    gLastY = y;

    // sensitivity
    const float s = 0.007f;
    gYaw   += (float)dx * s;
    gPitch += (float)dy * s;

    // clamp pitch so it doesn't flip too hard
    gPitch = std::max(-1.55f, std::min(1.55f, gPitch));
}

static void scroll_callback(GLFWwindow* /*window*/, double /*xoffset*/, double yoffset) {
    // Scroll moves slice index by ~1 voxel per tick (you can tune this).
    float step = 1.0f / (float)N;
    gSlice += (float)yoffset * step;

    // clamp to edges (voxel centers look best: [0.5/N, 1 - 0.5/N])
    float lo = 0.5f / (float)N;
    float hi = 1.0f - lo;
    gSlice = std::max(lo, std::min(hi, gSlice));
}

// ----------------------------- Setup -----------------------------
static void createQuad() {
    // Two triangles (6 verts), attribute is UV in [0,1]
    float quad[] = {
        // u, v
        0.f, 0.f,
        1.f, 0.f,
        1.f, 1.f,

        0.f, 0.f,
        1.f, 1.f,
        0.f, 1.f
    };

    glGenVertexArrays(1, &gVAO);
    glGenBuffers(1, &gVBO);

    glBindVertexArray(gVAO);
    glBindBuffer(GL_ARRAY_BUFFER, gVBO);
    glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STATIC_DRAW);

    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), (void*)0);

    glBindVertexArray(0);
}

static void createVolumeTexture() {
    glGenTextures(1, &gVolTex);
    glBindTexture(GL_TEXTURE_3D, gVolTex);

    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);

    // Allocate+upload once.
    uploadVolume3DTextureFull();

    glBindTexture(GL_TEXTURE_3D, 0);
}

static void initDemoVolume() {
    // Fill with a simple 3D Gaussian blob so you see something immediately.
    // Replace this with your own data generation/loading.
    std::mt19937 rng(std::random_device{}());

    gCube.assign((size_t)N * (size_t)N * (size_t)N, 0.0f);

    float cx = (N - 1) * 0.5f;
    float cy = (N - 1) * 0.5f;
    float cz = (N - 1) * 0.5f;

    float sigma = N * 0.18f;
    float inv2s2 = 1.0f / (2.0f * sigma * sigma);

    for (int z = 0; z < N; ++z) {
        for (int y = 0; y < N; ++y) {
            for (int x = 0; x < N; ++x) {
                float dx = x - cx;
                float dy = y - cy;
                float dz = z - cz;
                float r2 = dx*dx + dy*dy + dz*dz;
                float v  = std::exp(-r2 * inv2s2);
                gCube[idx3(x,y,z)] = v; // non-negative
            }
        }
    }

    computeMaxVal();
}

// ----------------------------- Main -----------------------------
int main() {
    if (!glfwInit()) {
        std::cerr << "Failed to init GLFW\n";
        return 1;
    }

    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);

    GLFWwindow* window = glfwCreateWindow(gWinW, gWinH, "Volume Slice Viewer", nullptr, nullptr);
    if (!window) {
        std::cerr << "Failed to create window\n";
        glfwTerminate();
        return 1;
    }
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);

    if (!gladLoadGLLoader((GLADloadproc)glfwGetProcAddress)) {
        std::cerr << "Failed to load GLAD\n";
        glfwDestroyWindow(window);
        glfwTerminate();
        return 1;
    }

    glViewport(0, 0, gWinW, gWinH);
    glfwSetFramebufferSizeCallback(window, framebuffer_size_callback);
    glfwSetMouseButtonCallback(window, mouse_button_callback);
    glfwSetCursorPosCallback(window, cursor_pos_callback);
    glfwSetScrollCallback(window, scroll_callback);

    // Build volume
    initDemoVolume();        
    // Create GL objects
    createQuad();

    GLuint vs = compileShader(GL_VERTEX_SHADER, kVS);
    GLuint fs = compileShader(GL_FRAGMENT_SHADER, kFS);
    if (!vs || !fs) return 1;
    gProg = linkProgram(vs, fs);
    glDeleteShader(vs);
    glDeleteShader(fs);
    if (!gProg) return 1;

    createVolumeTexture();

    // Uniform locations
    glUseProgram(gProg);
    GLint locMVP   = glGetUniformLocation(gProg, "uMVP");
    GLint locSlice = glGetUniformLocation(gProg, "uSlice");
    GLint locMaxV  = glGetUniformLocation(gProg, "uMaxVal");
    GLint locVol   = glGetUniformLocation(gProg, "uVolume");
    glUniform1i(locVol, 0); // texture unit 0

    // Main loop
    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();

        // Zoom controls
        if (glfwGetKey(window, GLFW_KEY_UP) == GLFW_PRESS)   gCamDist = std::max(0.6f, gCamDist - 0.03f);
        if (glfwGetKey(window, GLFW_KEY_DOWN) == GLFW_PRESS) gCamDist = std::min(10.0f, gCamDist + 0.03f);
        if (glfwGetKey(window, GLFW_KEY_1) == GLFW_PRESS) {
            resetCallback();
            uploadVolume3DTextureFull();
        }


        // Matrices
        float aspect = (float)gWinW / (float)gWinH;
        Mat4 P = mat4_perspective(gFovDeg * 3.14159265f / 180.0f, aspect, 0.05f, 50.0f);
        Mat4 V = mat4_translate(0.0f, 0.0f, -gCamDist);
        Mat4 M = mat4_mul(mat4_rotate_y(gYaw), mat4_rotate_x(gPitch));
        Mat4 MVP = mat4_mul(P, mat4_mul(V, M));

        // Draw
        glClearColor(0.08f, 0.08f, 0.09f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        glEnable(GL_DEPTH_TEST);

        glUseProgram(gProg);
        glUniformMatrix4fv(locMVP, 1, GL_FALSE, MVP.m);
        glUniform1f(locSlice, gSlice);
        glUniform1f(locMaxV, gMaxVal);

        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_3D, gVolTex);

        glBindVertexArray(gVAO);
        glDrawArrays(GL_TRIANGLES, 0, 6);
        glBindVertexArray(0);

        glfwSwapBuffers(window);
    }

    // Cleanup
    glDeleteTextures(1, &gVolTex);
    glDeleteProgram(gProg);
    glDeleteBuffers(1, &gVBO);
    glDeleteVertexArrays(1, &gVAO);

    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}