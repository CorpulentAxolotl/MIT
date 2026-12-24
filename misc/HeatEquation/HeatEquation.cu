#include <C:/Code/glad/glad.h>
#define GLFW_INCLUDE_NONE
#include <C:/Code/glfw/include/GLFW/glfw3.h>
#include <iostream>
#include <vector>
#include <cmath>
#include <C:\Program Files\NVIDIA GPU Computing Toolkit\CUDA\v13.0\include\cuda_runtime.h>

double PI = 3.141592653589;
__global__ void stepHE(float* arr, float* out, float d, int n) {
    int idx = blockIdx.x * blockDim.x + threadIdx.x;
    if (idx > n-1) {
        return;
    }
    float rate = ((idx==n-1 ? arr[0] : arr[idx+1]) - 2*arr[idx] + (idx==0 ? arr[n-1] : arr[idx-1]))/(d*d);
    float dt = d*d*0.4; // below 0.5 cuz of stability
    out[idx] = arr[idx] + rate*dt;
    if (idx == 1) out[0] = out[idx];
}

const char* vertexShaderSource = R"(
#version 330 core
layout (location = 0) in float aY;

// Uniforms
uniform float segmentLength;

void main() {
    float x = -1.0 + segmentLength * gl_VertexID;
    gl_Position = vec4(x, aY, 0.0, 1.0);
}
)";

const char* fragmentShaderSource = R"(
#version 330 core
out vec4 FragColor;
void main() {
    FragColor = vec4(1.0, 0.0, 0.0, 1.0);
}
)";

// generate only Y-values
void generateSine(std::vector<float>& yVals, double width, int numSegments, float scale) {
    yVals.clear();
    for (int i = 0; i <= numSegments; i++) {
        float x = -width/2 + (width * i / numSegments);
        float y = 5*abs(abs(abs(x)-0.5)-0.25)-1.25; // "Sine" function, can be any funciton.
        y *= scale;
        yVals.push_back(y);
    }
}

int main() {
    // GLFW setup
    glfwInit();
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);

    GLFWwindow* window = glfwCreateWindow(800, 600, "Linear Heat Equation", nullptr, nullptr);
    glfwMakeContextCurrent(window);

    if (!gladLoadGLLoader((GLADloadproc)glfwGetProcAddress)) {
        std::cerr << "GLAD init failed\n";
        return -1;
    }

    // Shader compile
    GLuint vs = glCreateShader(GL_VERTEX_SHADER);
    glShaderSource(vs, 1, &vertexShaderSource, NULL);
    glCompileShader(vs);

    GLuint fs = glCreateShader(GL_FRAGMENT_SHADER);
    glShaderSource(fs, 1, &fragmentShaderSource, NULL);
    glCompileShader(fs);

    GLuint shader = glCreateProgram();
    glAttachShader(shader, vs);
    glAttachShader(shader, fs);
    glLinkProgram(shader);

    glDeleteShader(vs);
    glDeleteShader(fs);

    // VAO/VBO setup
    GLuint VAO, VBO;
    glGenVertexArrays(1, &VAO);
    glGenBuffers(1, &VBO);

    glBindVertexArray(VAO);
    glBindBuffer(GL_ARRAY_BUFFER, VBO);

    glVertexAttribPointer(0, 1, GL_FLOAT, GL_FALSE, sizeof(float), (void*)0);
    glEnableVertexAttribArray(0);

    // sine params

    int numSegments = 400;
    double width = 2;
    double d = width/numSegments;
    float amp = 0.4f;
    std::cout << d;
    float segmentLength = 2.0f / numSegments;
    
    std::vector<float> yVals;
    generateSine(yVals, width, numSegments, amp);
    
    float* d_arr;
    float* d_arr_out;
    size_t bytes = (numSegments+1) * sizeof(float);
    
    cudaMalloc(&d_arr, bytes);
    cudaMalloc(&d_arr_out, bytes);

    cudaMemcpy(d_arr, yVals.data(), bytes, cudaMemcpyHostToDevice);
    glBufferData(GL_ARRAY_BUFFER, yVals.size() * sizeof(float), nullptr, GL_DYNAMIC_DRAW);

    GLint segLoc = glGetUniformLocation(shader, "segmentLength");

    glLineWidth(2.0f);
    int threadsPerBlock = 256;
    int blocks = (numSegments + 1 + threadsPerBlock - 1) / threadsPerBlock;
    while (!glfwWindowShouldClose(window)) {
        stepHE<<<blocks, threadsPerBlock>>>(d_arr, d_arr_out, d, (numSegments+1));
        cudaDeviceSynchronize();
        cudaError_t err = cudaGetLastError();
        if (err != cudaSuccess) std::cerr << "CUDA error: " << cudaGetErrorString(err) << "\n";
        float* tmp = d_arr;
        d_arr = d_arr_out;
        d_arr_out = tmp;
        
        cudaMemcpy(yVals.data(), d_arr, bytes, cudaMemcpyDeviceToHost);

        glBindBuffer(GL_ARRAY_BUFFER, VBO);
        glBufferSubData(GL_ARRAY_BUFFER, 0, yVals.size() * sizeof(float), yVals.data());

        glClearColor(0.1f, 0.1f, 0.1f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);

        glUseProgram(shader);
        glUniform1f(segLoc, segmentLength);

        glBindVertexArray(VAO);
        glDrawArrays(GL_LINE_STRIP, 0, yVals.size());

        glfwSwapBuffers(window);
        glfwPollEvents();
    }

    glfwTerminate();
    return 0;
}
