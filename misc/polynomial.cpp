#include <cmath>
#include <iostream>
#include <tuple>

using namespace std;
/*
double pow0(double base, int power) {
    double ans = 1;
    int mult = base;
    while (power > 0) {
        if (power%2 != 0) {
            ans *= mult;
        }
        mult *= mult;
        power /= 2;
    }
    return ans;
}
double fabs0(double n) {
    if (n < 0) {
        return -n;
    } else {
        return n;
    }
}
*/
//create an algorithm that calculates the polynomial based on values
float* solve(float** matrix1, float* result1, int n);
tuple<float**,float*,bool> gauss(float** matrix0, float* result, int n);
float* deltay(float* points0, int n);
bool same(float* points2, int n);
void printMatrix(float** matrix, int n);
void printArray(float* arr, int size);
int main() {
    int max;
    cout << "number of points: ";
    cin >> max;
    float** points = new float*[max];
    for (int i = 0; i < max; ++i) {
        points[i] = new float[max];
    }
    for (int i = 0; i < max; i++) {
        cout << i+1 << " | ";
        cin >> points[0][i];
    }
    int power = 0;
    while (!same(points[power],max-power) && max-power > 0) { //check if change is same(linear) or if soe is still solveable
        delete[] points[power + 1];
        points[power+1] = deltay(points[power],max-power);
        power += 1;
    }
    if (power == max) {
        cout << "you unsigma";
        return 0;
    }
    float** matrix = new float*[power+1];
    for (int i = 0; i < power+1; i++) {
        matrix[i] = new float[power+1];
    }
    float* resultant = new float[power+1];
    for (int y = 0; y < power+1; y++) {
        for (int x = 0; x < power+1; x++) {
            matrix[y][power-x] = pow((y+1),x);
        }
        resultant[y] = points[0][y];
    }
    bool passing = false;
    while (!passing) {
        tuple<float**,float*,bool> ans = gauss(matrix, resultant, power+1);
        matrix = get<0>(ans);
        resultant = get<1>(ans);
        passing = get<2>(ans);
    }
    float* answer = solve(matrix, resultant, power+1);
    bool printed = false;
    for (int i = 0; i < power + 1; i++) {
        if (fabs(answer[i] < 1e-5)) continue;
        if (printed) {
            cout << " + ";
        }
        cout << answer[i] << "x^" << power-i;
        printed = true;
    }
    cout << endl << "Press Enter to exit..." << endl;
    cin.get();
    cin.get();
    return 0;
}
float* solve(float** matrix1, float* result1, int n) {
    int x = n-1, y = n-1;
    float* answer = new float[n];
    for (x; x >= 0; x--) {
        for (int i = x; i < n-1; i++) {
            result1[y] -= answer[i+1]*matrix1[y][i+1];
        }
        answer[y] = result1[y]/matrix1[y][x];
        y--;
    }
    return answer;
}

tuple<float**,float*,bool> gauss(float** matrix0, float* result, int n) {
    //check
    int x = 0, y = 0;
    int ab;
    for (ab = 0;matrix0[n-y-1][x] == 0 && ab < n;ab++) {
        for (int i = 0; i < n-ab-1 && matrix0[n-y-1][x] == 0; i++) {
            x = ab, 
            y = i;
        }
    }
    if (ab == n) {
        return make_tuple(matrix0,result, true);
    }
    
    for (int i = x+1; i < n; i++) {
        matrix0[n-y-1][i] -= matrix0[n-y-2][i]*matrix0[n-y-1][x]/matrix0[n-y-2][x];
    }
    result[n-y-1] -= result[n-y-2]*matrix0[n-y-1][x]/matrix0[n-y-2][x];
    if (fabs(result[n-y-1]) < 1e-6) result[n-y-1] = 0;
    matrix0[n-y-1][x] = 0;
    return make_tuple(matrix0, result, false);
}
float* deltay(float* points0, int n) {
    float* points1 = new float[n];
    for (int i = 0; i < n-1; i++) {
        points1[i] = points0[i+1]-points0[i];
    }
    return points1;
}
bool same(float* points2, int n) {
    float p = points2[0];
    for (int i = 0; i < n - 1; i++) {
        if (fabs(points2[i + 1] - p) > 1e-6) { // Use a small tolerance
            return false;
        }
    }
    return true;
}
void printMatrix(float** matrix, int n) {
    for (int i = 0; i < n; ++i) {
        for (int j = 0; j < n; ++j) {
            cout << matrix[i][j] << " ";
        }
        cout << endl;
    }
}
void printArray(float* arr, int size) {
    for (int i = 0; i < size; ++i) {
        cout << arr[i] << " ";
    }
    cout << endl;
}