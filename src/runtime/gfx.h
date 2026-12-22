#pragma once

#include <cstdint>

namespace vyx::gfx {

int create(int width, int height, const char* title, const char* backend);
void beginFrame(int app);
void clear(int app, double red, double green, double blue, double alpha);
void endFrame(int app);
bool shouldClose(int app);
void destroy(int app);
void shutdown();
const char* lastError();

int createCamera(double fovDegrees, double nearPlane, double farPlane);
void cameraLookAt(int cameraHandle, double eyeX, double eyeY, double eyeZ,
                  double targetX, double targetY, double targetZ);
int createMesh(const float* vertices, int vertexCount, const std::uint32_t* indices, int indexCount);
int createCubeMesh(double size);
int createLitMaterial(double red, double green, double blue);
void draw(int appHandle, int cameraHandle, int meshHandle, int materialHandle,
          double x, double y, double z);

}
