#include "glad/glad.h"
#include <GLFW/glfw3.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <vector>
#include <random>
#include <iostream>
#include <cmath>
#include <string>
#include <numbers>

#include <Eigen/SparseCore>
#include "Spectra/SymEigsSolver.h"
#include "Spectra/MatOp/SparseSymMatProd.h"

float3 electron1 = make_float3(0.0f, 0.0f, 0.7f);
// ----------------------------- Settings -----------------------------
static int   gWidth  = 1280;
static int   gHeight = 720;

static bool  gDragging = false;
static double gLastX = 0.0, gLastY = 0.0;

// Orbit camera parameters
static float gYaw   = glm::radians(45.0f);
static float gPitch = glm::radians(25.0f);
static float gDist  = 4.0f;

const int N2 = 100;
constexpr double L = 3.0;
// ----------------------------- Shaders -----------------------------
static const char* kVertexShader = R"GLSL(
#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aColor;

uniform mat4 uView;
uniform mat4 uProj;

uniform float uBasePointSize;
uniform float uMinPointSize;
uniform float uMaxPointSize;

out vec3 vViewPos;
out vec3 vColor;

void main() {
    vec4 viewPos4 = uView * vec4(aPos, 1.0);
    vViewPos = viewPos4.xyz;
    vColor = aColor;

    gl_Position = uProj * viewPos4;

    float dist = max(0.001, -viewPos4.z);  // camera looks down -Z in view space
    float size = uBasePointSize / dist;

    gl_PointSize = clamp(size, uMinPointSize, uMaxPointSize);
}
)GLSL";

static const char* kFragmentShader = R"GLSL(
#version 330 core
in vec3 vViewPos;
out vec4 FragColor;

uniform vec3 uLightDirView;
in vec3 vColor;

void main() {
    // gl_PointCoord is in [0,1]x[0,1] across the point sprite
    vec2 p = gl_PointCoord * 2.0 - 1.0; // map to [-1,1]
    float r2 = dot(p, p);
    if (r2 > 1.0) discard;

    float z = sqrt(1.0 - r2);
    vec3 N = normalize(vec3(p.x, p.y, z));

    float ndl = max(dot(N, normalize(-uLightDirView)), 0.0);
    float ambient = 0.25;
    float diffuse = 0.85 * ndl;

    // specular
    vec3 V = normalize(-vViewPos);
    vec3 L = normalize(-uLightDirView);
    vec3 H = normalize(L + V);
    float spec = pow(max(dot(N, H), 0.0), 64.0) * 0.35;

    vec3 col = vColor * (ambient + diffuse) + vec3(spec);

    // slight edge darkening to feel rounder
    float edge = smoothstep(1.0, 0.4, z);
    col *= mix(0.85, 1.0, edge);

    FragColor = vec4(col, 1.0);
}
)GLSL";

// ----------------------------- Utilities -----------------------------

class AliasSampler {
public:
    AliasSampler() = default;
    template <class WeightT>
    AliasSampler(const std::vector<WeightT>& weights, std::mt19937& rng) {
        rng_ = &rng;
        build(weights);
    }

    // rebuild if weights change
    template <class WeightT>
    void rebuild(const std::vector<WeightT>& weights) {
        build(weights);
    }

    // draw one sample in O(1)
    int sample() {
        if (!rng_) throw std::runtime_error("AliasSampler not initialized with RNG.");
        if (n_ == 0) throw std::runtime_error("AliasSampler: empty distribution.");

        std::uniform_int_distribution<int> colDist(0, n_ - 1);
        int i = colDist(*rng_);

        std::uniform_real_distribution<double> u01(0.0, 1.0);
        double u = u01(*rng_);

        return (u < prob_[i]) ? i : alias_[i];
    }

    int size() const { return n_; }

private:
    template <class WeightT>
    void build(const std::vector<WeightT>& weights) {
        n_ = static_cast<int>(weights.size());
        if (n_ == 0) {
            prob_.clear();
            alias_.clear();
            return;
        }

        // validate and sum weights
        double sum = 0.0;
        for (int i = 0; i < n_; ++i) {
            double w = static_cast<double>(weights[i]);
            if (!(w >= 0.0)) { // also rejects NaN
                throw std::invalid_argument("AliasSampler: weights must be non-negative (and not NaN).");
            }
            sum += w;
        }
        if (!(sum > 0.0)) {
            throw std::invalid_argument("AliasSampler: at least one weight must be > 0.");
        }

        // scale so that average weight is 1.0
        std::vector<double> scaled(n_);
        scaled.reserve(n_);
        double factor = static_cast<double>(n_) / sum;
        for (int i = 0; i < n_; ++i) scaled[i] = static_cast<double>(weights[i]) * factor;

        prob_.assign(n_, 0.0);
        alias_.assign(n_, 0);

        // underfull and upperfull
        std::vector<int> small;
        std::vector<int> large;
        small.reserve(n_);
        large.reserve(n_);

        for (int i = 0; i < n_; ++i) {
            if (scaled[i] < 1.0) small.push_back(i);
            else                 large.push_back(i);
        }

        // construct alias table
        while (!small.empty() && !large.empty()) {
            int s = small.back(); small.pop_back();
            int l = large.back(); large.pop_back();

            prob_[s] = scaled[s]; // [0,1)
            alias_[s] = l;

            // decrease l by the deficit of s
            scaled[l] = (scaled[l] + scaled[s]) - 1.0;

            if (scaled[l] < 1.0) small.push_back(l);
            else                 large.push_back(l);
        }

        // whatever remains has prob 1
        for (int i : large) {
            prob_[i] = 1.0;
            alias_[i] = i;
        }
        for (int i : small) {
            // for safety
            prob_[i] = 1.0;
            alias_[i] = i;
        }

        // clamp to [0,1] to be extra safe with rounding
        for (int i = 0; i < n_; ++i) {
            if (prob_[i] < 0.0) prob_[i] = 0.0;
            if (prob_[i] > 1.0) prob_[i] = 1.0;
        }
    }

private:
    std::mt19937* rng_ = nullptr;
    int n_ = 0;
    std::vector<double> prob_;
    std::vector<int> alias_;
};


static GLuint CompileShader(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        GLint len = 0;
        glGetShaderiv(s, GL_INFO_LOG_LENGTH, &len);
        std::string log(len, '\0');
        glGetShaderInfoLog(s, len, &len, log.data());
        std::cerr << "Shader compile error:\n" << log << "\n";
    }
    return s;
}

static GLuint LinkProgram(GLuint vs, GLuint fs) {
    GLuint p = glCreateProgram();
    glAttachShader(p, vs);
    glAttachShader(p, fs);
    glLinkProgram(p);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        GLint len = 0;
        glGetProgramiv(p, GL_INFO_LOG_LENGTH, &len);
        std::string log(len, '\0');
        glGetProgramInfoLog(p, len, &len, log.data());
        std::cerr << "Program link error:\n" << log << "\n";
    }
    glDetachShader(p, vs);
    glDetachShader(p, fs);
    return p;
}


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

// ----------------------------- Input Callbacks -----------------------------
static void FramebufferSizeCallback(GLFWwindow*, int w, int h) {
    gWidth = w; gHeight = h;
    glViewport(0, 0, w, h);
}
bool gRightDown;
static void MouseButtonCallback(GLFWwindow* win, int button, int action, int mods) {
    gRightDown = false;
    (void)mods;
    if (button == GLFW_MOUSE_BUTTON_LEFT) {
        if (action == GLFW_PRESS) {
            gDragging = true;
            glfwGetCursorPos(win, &gLastX, &gLastY);
        } else if (action == GLFW_RELEASE) {
            gDragging = false;
        }
    }
    if (button == GLFW_MOUSE_BUTTON_RIGHT)
    {
        if (action == GLFW_PRESS)
        {
            gRightDown = true;
        }
    }
}

std::mt19937 rng2(std::random_device{}());
AliasSampler sampler;
static void KeyCallback(GLFWwindow* window,
                        int key,
                        int scancode,
                        int action,
                        int mods)
{

    (void)scancode;
    (void)mods;

    if (key == GLFW_KEY_ESCAPE && action == GLFW_PRESS)
    {
        glfwSetWindowShouldClose(window, true);
    }

    if (key == GLFW_KEY_1 && action == GLFW_PRESS)
    {
        std::cout << "1 pressed\n";
        // auto waveF = [&](float r, float theta, float phi, float aB, float aB3) {
        //     return 1.0/3.14159265/aB3*exp(-2*r/aB);
        // };
        if (1) {
            
            float aB = 0.529f;
            float aB3 = aB * aB * aB;
            //float rF = 4;

            const int ni = N2 - 2;          // 98 interior points per axis
            const int n  = ni * ni * ni;    // 98^3

            const double h = 2.0 * L / N2;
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

                // map interior-local -> full grid index (1...N2-2)
                int ii = ix + 1;
                int jj = iy + 1;
                int kk = iz + 1;

                double x = -L + ii * h;
                double y = -L + jj * h;
                double z = -L + kk * h;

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

                double V =
                    -2.0 / sqrt((double)cor.x*cor.x + (double)cor.y*cor.y + (double)cor.z*cor.z + 1e-6 * L * L * L)
                    +1.5 / sqrt((double)dx*dx + (double)dy*dy + (double)dz*dz + 1e-6 * L * L * L);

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

            std::vector<double> psi_full(N2 * N2 * N2, 0.0);

            auto full_idx = [=](int i, int j, int k) {
                return (i * N2 + j) * N2 + k;
            };

            for (int ix = 0; ix < ni; ix++)
            for (int iy = 0; iy < ni; iy++)
            for (int iz = 0; iz < ni; iz++)
            {
                int p = (ix * ni + iy) * ni + iz;

                // shift to full-grid coordinates (1...N2-2)
                int i = ix + 1;
                int j = iy + 1;
                int k = iz + 1;

                double v = psi[p];
                psi_full[ full_idx(i, j, k) ] = v * v;
            }

            sampler.rebuild(psi_full);
        }
    }
}

static void CursorPosCallback(GLFWwindow*, double x, double y) {
    if (!gDragging) return;

    double dx = x - gLastX;
    double dy = y - gLastY;
    gLastX = x;
    gLastY = y;

    const float sensitivity = 0.005f;

    gYaw   += (float)dx * sensitivity;
    gPitch += (float)dy * sensitivity;

    // Clamp pitch to avoid flipping
    const float maxPitch = glm::radians(89.0f);
    gPitch = glm::clamp(gPitch, -maxPitch, maxPitch);
}

static void ScrollCallback(GLFWwindow*, double, double yoff) {
    // Zoom in/out
    gDist *= (float)std::pow(0.90, yoff);
    gDist = glm::clamp(gDist, 1.2f, 20.0f);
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

    GLFWwindow* win = glfwCreateWindow(gWidth, gHeight, "Static Charges Alias Method", nullptr, nullptr);
    if (!win) {
        std::cerr << "Failed to create window\n";
        glfwTerminate();
        return 1;
    }
    glfwMakeContextCurrent(win);
    glfwSwapInterval(1);

    glfwSetFramebufferSizeCallback(win, FramebufferSizeCallback);
    glfwSetMouseButtonCallback(win, MouseButtonCallback);
    glfwSetKeyCallback(win, KeyCallback);
    glfwSetCursorPosCallback(win, CursorPosCallback);
    glfwSetScrollCallback(win, ScrollCallback);

    if (!gladLoadGLLoader((GLADloadproc)glfwGetProcAddress)) {
        std::cerr << "Failed to init GLAD\n";
        return 1;
    }

    glEnable(GL_DEPTH_TEST);
    glEnable(GL_PROGRAM_POINT_SIZE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    // Compile shaders
    GLuint vs = CompileShader(GL_VERTEX_SHADER, kVertexShader);
    GLuint fs = CompileShader(GL_FRAGMENT_SHADER, kFragmentShader);
    GLuint prog = LinkProgram(vs, fs);
    glDeleteShader(vs);
    glDeleteShader(fs);

    // create points
    const int N = 3000 + 1;
    std::vector<glm::vec3> base(N);
    std::vector<glm::vec3> pos(N);
    std::vector<glm::vec3> col(N, glm::vec3(0.35f, 0.75f, 1.0f));

    std::mt19937 rng(12345);
    std::uniform_real_distribution<float> dist(-1.0f, 1.0f);
    

    for (int i = 0; i < N; i++) {
        // base positions in a cube
        base[i] = glm::vec3(dist(rng), dist(rng), dist(rng));
        pos[i]  = base[i];
    }
    pos[N - 1] = glm::vec3(0, 0, 0);
    // VBO/VAO
    GLuint vao = 0, vbo = 0, cbo = 0;

    glGenVertexArrays(1, &vao);
    glGenBuffers(1, &vbo);
    glGenBuffers(1, &cbo);

    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(glm::vec3) * pos.size(), pos.data(), GL_DYNAMIC_DRAW);

    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(glm::vec3), (void*)0);
    glEnableVertexAttribArray(0);

    glBindBuffer(GL_ARRAY_BUFFER, cbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(glm::vec3) * col.size(), col.data(), GL_DYNAMIC_DRAW);

    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(glm::vec3), (void*)0);
    glEnableVertexAttribArray(1);

    glBindVertexArray(0);

    // uniform locations
    GLint uView  = glGetUniformLocation(prog, "uView");
    GLint uProj  = glGetUniformLocation(prog, "uProj");
    GLint uLight = glGetUniformLocation(prog, "uLightDirView");

    GLint uBaseSize = glGetUniformLocation(prog, "uBasePointSize");
    GLint uMinSize  = glGetUniformLocation(prog, "uMinPointSize");
    GLint uMaxSize  = glGetUniformLocation(prog, "uMaxPointSize");
    float aB = 0.529f;
    float aB3 = aB * aB * aB;
    float rF = 4;

    float h = 2.0f/N2;
    std::vector<double> probabilities(N2 * N2 * N2, 0.0);

    auto to_idx = [&](float t) {
        int idx = (int)floorf(N2 * (t + 1.0f) * 0.5f); // [-1,1) -> [0,99]
        if (idx < 0) idx = 0;
        if (idx >= N2) idx = N2 - 1;
        return idx;
    };
    auto waveF = [&](float r, float theta, float phi, float aB, float aB3) {
            r *= 3;
            return pow(exp(-2*r/3/aB) * pow(r/aB, 4) * pow(3*pow(cos(theta), 2) - 1, 2),1.5);
        };
    for (float i = -1; i < 1; i += h) {
        for (float j = -1; j < 1; j += h) {
            for (float k = -1; k < 1; k += h) {
                float3 p = make_float3(i*rF, j*rF, k*rF);
                float r = sqrtf(p.x*p.x + p.y*p.y + p.z*p.z);
                float theta = 3.14159265/2;
                if (p.z != 0) theta = atan(sqrtf(p.x*p.x + p.y*p.y)/p.z);
                float phi = 3.14159265/2;
                if (p.x != 0) phi = atan2(p.y, p.x);

                float density = waveF(r, theta, phi, aB, aB3);

                int xi = to_idx(i), yj = to_idx(j), zk = to_idx(k);
                probabilities[xi*N2*N2 + yj*N2 + zk] = density;
            }
        }
    }

    sampler = AliasSampler(probabilities, rng2);

    auto clamp01 = [](float x){ return std::max(0.0f, std::min(1.0f, x)); };

    auto lerp = [](const glm::vec3& a, const glm::vec3& b, float t){
        return a * (1.0f - t) + b * t;
    };

    // Main loop
    while (!glfwWindowShouldClose(win)) {
        glfwPollEvents();

        if (gRightDown) {
            for (int i = 0; i < N - 1; i++) {
                int randomN = sampler.sample();

                // grid index -> normalized render coords in [-1,1]
                // randomN -> (ix,iy,iz)
                int ix = randomN / (N2 * N2);
                int iy = (randomN % (N2 * N2)) / N2;
                int iz = randomN % N2;

                // physical grid spacing must match solver
                float h_phys = (float)(2.0 * L / N2);

                // physical coordinates in [-L, L]
                float x_phys = (float)(-L + ix * h_phys);
                float y_phys = (float)(-L + iy * h_phys);
                float z_phys = (float)(-L + iz * h_phys);

                // render coordinates in [-1,1] (just a scaled view of the physical space)
                pos[i] = glm::vec3(x_phys / (float)L,
                                y_phys / (float)L,
                                z_phys / (float)L);

                // distance in physical space (consistent with electron1 and V)
                glm::vec3 pphys(x_phys, y_phys, z_phys);
                glm::vec3 ephys(electron1.x, electron1.y, electron1.z);
                float d = glm::length(pphys - ephys);

                float d0 = 0.1f;  // close
                float d1 = 2.0f;  // far
                float t  = clamp01((d - d0) / (d1 - d0));

                glm::vec3 hot(1.0f, 0.2f, 0.1f);   // near electron
                glm::vec3 cold(0.1f, 0.6f, 1.0f);  // far away
                col[i] = lerp(hot, cold, t);
            }
        }
        // Upload updated positions
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(glm::vec3) * pos.size(), pos.data());

        glBindBuffer(GL_ARRAY_BUFFER, cbo);
        glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(glm::vec3) * col.size(), col.data());

        glClearColor(0.06f, 0.06f, 0.08f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        // Build orbit camera
        glm::vec3 target(0.0f, 0.0f, 0.0f);

        // Spherical coords -> cartesian
        glm::vec3 camPos(
            gDist * std::cos(gPitch) * std::cos(gYaw),
            gDist * std::sin(gPitch),
            gDist * std::cos(gPitch) * std::sin(gYaw)
        );

        glm::mat4 view = glm::lookAt(camPos, target, glm::vec3(0,1,0));
        float aspect = (gHeight == 0) ? 1.0f : (float)gWidth / (float)gHeight;
        glm::mat4 proj = glm::perspective(glm::radians(60.0f), aspect, 0.05f, 100.0f);

        // Light dir (world) -> view space
        glm::vec3 lightDirWorld = glm::normalize(glm::vec3(-0.4f, -1.0f, -0.2f));
        glm::vec3 lightDirView  = glm::mat3(view) * lightDirWorld;

        glUseProgram(prog);
        glUniformMatrix4fv(uView, 1, GL_FALSE, &view[0][0]);
        glUniformMatrix4fv(uProj, 1, GL_FALSE, &proj[0][0]);
        glUniform3fv(uLight, 1, &lightDirView[0]);


        // Tune sphere size:
        // Larger base = bigger spheres. Clamp helps prevent huge near-camera blobs.
        glUniform1f(uBaseSize, 4.5f);
        glUniform1f(uMinSize, 0.05f);
        glUniform1f(uMaxSize, 12.0f);

        glBindVertexArray(vao);
        glDrawArrays(GL_POINTS, 0, N);
        glBindVertexArray(0);

        glfwSwapBuffers(win);
    }

    glDeleteProgram(prog);
    glDeleteBuffers(1, &vbo);
    glDeleteBuffers(1, &cbo);
    glDeleteVertexArrays(1, &vao);

    glfwDestroyWindow(win);
    glfwTerminate();
    return 0;
}
