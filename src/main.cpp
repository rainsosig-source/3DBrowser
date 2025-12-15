/**
 * 3D Web Browser - CEF + OpenGL Integration Test
 * 
 * This file demonstrates rendering web pages as textures in 3D space.
 */

#include <glad/glad.h>
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>

#include <include/cef_app.h>
#include <include/cef_browser.h>
#include <include/cef_client.h>
#include <include/cef_render_handler.h>
#include <include/cef_command_line.h>

#include <iostream>
#include <vector>
#include <mutex>
#include <string>
#include <algorithm>
#include <cmath>
#include <memory>
#include <limits>

// Window size
const unsigned int WINDOW_WIDTH = 1280;
const unsigned int WINDOW_HEIGHT = 720;

// Web page texture size
const int WEB_WIDTH = 1024;
const int WEB_HEIGHT = 768;

// Camera settings
float cameraDistance = 5.0f;
float rotationX = 0.0f;
float rotationY = 0.0f;

// Mouse state
bool mousePressed = false;
double lastMouseX = 0.0, lastMouseY = 0.0;

// Web interaction mode
bool webInteractionMode = false;
float quadWidth = 0.0f;
float quadHeight = 2.0f;

// UX improvements
std::string notificationMessage = "";
float notificationTimer = 0.0f;
char globalUrlBuffer[512] = {0};
bool urlBarFocused = false;

// Forward declarations
class BrowserRenderHandler;
class BrowserClient;

// Web plane structure - each plane has its own browser and texture
struct WebPlane {
    CefRefPtr<BrowserClient> client;
    CefRefPtr<BrowserRenderHandler> renderHandler;
    GLuint texture = 0;
    std::vector<unsigned char> textureBuffer;
    std::mutex textureMutex;
    bool textureNeedsUpdate = false;
    glm::vec3 position = glm::vec3(0.0f);  // Position in 3D space
    float zOffset = 0.0f;  // Depth offset for stacking
    std::string currentUrl;
    char urlBuffer[512] = {0};  // URL input buffer for this plane
    bool isActive = true;
};

// Global web planes
std::vector<std::shared_ptr<WebPlane>> webPlanes;
int activePlaneIndex = 0;  // Currently focused plane

// Global camera matrices for coordinate calculation
glm::mat4 g_view;
glm::mat4 g_projection;
GLFWwindow* g_window = nullptr;

// Shader source code
const char* vertexShaderSource = R"(
#version 330 core
layout (location = 0) in vec3 aPos;
layout (location = 1) in vec2 aTexCoord;

out vec2 TexCoord;

uniform mat4 model;
uniform mat4 view;
uniform mat4 projection;

void main() {
    gl_Position = projection * view * model * vec4(aPos, 1.0);
    TexCoord = aTexCoord;
}
)";

const char* fragmentShaderSource = R"(
#version 330 core
out vec4 FragColor;
in vec2 TexCoord;

uniform sampler2D webPageTexture;

void main() {
    FragColor = texture(webPageTexture, TexCoord);
}
)";

// CEF App - controls command line arguments
class BrowserApp : public CefApp {
public:
    void OnBeforeCommandLineProcessing(
        const CefString& process_type,
        CefRefPtr<CefCommandLine> command_line) override {
        // Disable GPU completely for windowless rendering
        // This prevents conflicts between CEF's GPU process and our OpenGL context
        command_line->AppendSwitch("disable-gpu");
        command_line->AppendSwitch("disable-gpu-compositing");
        command_line->AppendSwitch("disable-gpu-vsync");
        command_line->AppendSwitch("disable-gpu-shader-disk-cache");
        command_line->AppendSwitchWithValue("use-angle", "swiftshader");
        command_line->AppendSwitch("enable-begin-frame-scheduling");
        
        // Single process mode - avoids subprocess communication issues
        command_line->AppendSwitch("single-process");
    }

    IMPLEMENT_REFCOUNTING(BrowserApp);
};

// CEF Render Handler - receives painted pixels from web page
class BrowserRenderHandler : public CefRenderHandler {
public:
    WebPlane* plane_ = nullptr;  // Pointer to the web plane this handler belongs to
    
    void SetPlane(WebPlane* plane) { plane_ = plane; }
    
    void GetViewRect(CefRefPtr<CefBrowser> browser, CefRect& rect) override {
        rect = CefRect(0, 0, WEB_WIDTH, WEB_HEIGHT);
    }

    void OnPaint(CefRefPtr<CefBrowser> browser,
                 PaintElementType type,
                 const RectList& dirtyRects,
                 const void* buffer,
                 int width, int height) override {
        if (!plane_) return;
        
        std::lock_guard<std::mutex> lock(plane_->textureMutex);
        
        // Copy pixel data to the plane's buffer
        size_t bufferSize = width * height * 4;
        if (plane_->textureBuffer.size() != bufferSize) {
            plane_->textureBuffer.resize(bufferSize);
        }
        memcpy(plane_->textureBuffer.data(), buffer, bufferSize);
        plane_->textureNeedsUpdate = true;
    }

    IMPLEMENT_REFCOUNTING(BrowserRenderHandler);
};

// CEF Client with RequestHandler for link navigation
class BrowserClient : public CefClient,
                      public CefLifeSpanHandler,
                      public CefRequestHandler {
public:
    WebPlane* plane_ = nullptr;
    std::string pendingPopupUrl_;
    bool isFirstNavigation_ = true;  // Track first navigation (initial load)
    
    BrowserClient(CefRefPtr<BrowserRenderHandler> renderHandler)
        : renderHandler_(renderHandler) {}

    void SetPlane(WebPlane* plane) { plane_ = plane; }

    CefRefPtr<CefRenderHandler> GetRenderHandler() override {
        return renderHandler_;
    }

    CefRefPtr<CefLifeSpanHandler> GetLifeSpanHandler() override {
        return this;
    }
    
    CefRefPtr<CefRequestHandler> GetRequestHandler() override {
        return this;
    }

    void OnAfterCreated(CefRefPtr<CefBrowser> browser) override {
        browser_ = browser;
    }

    // Handle popup windows (target="_blank", window.open)
    bool OnBeforePopup(CefRefPtr<CefBrowser> browser,
                       CefRefPtr<CefFrame> frame,
                       int popup_id,
                       const CefString& target_url,
                       const CefString& target_frame_name,
                       CefLifeSpanHandler::WindowOpenDisposition target_disposition,
                       bool user_gesture,
                       const CefPopupFeatures& popupFeatures,
                       CefWindowInfo& windowInfo,
                       CefRefPtr<CefClient>& client,
                       CefBrowserSettings& settings,
                       CefRefPtr<CefDictionaryValue>& extra_info,
                       bool* no_javascript_access) override {
        std::cout << "[Popup] URL: " << target_url.ToString() << std::endl;
        pendingPopupUrl_ = target_url.ToString();
        return true;
    }
    
    // Intercept regular link navigation - open in new plane
    bool OnOpenURLFromTab(CefRefPtr<CefBrowser> browser,
                          CefRefPtr<CefFrame> frame,
                          const CefString& target_url,
                          CefRequestHandler::WindowOpenDisposition target_disposition,
                          bool user_gesture) override {
        // Only intercept user-initiated navigation to new tabs/windows
        if (user_gesture && target_disposition != CEF_WOD_CURRENT_TAB) {
            std::cout << "[OpenURL] New window requested: " << target_url.ToString() << std::endl;
            pendingPopupUrl_ = target_url.ToString();
            return true;  // Cancel, we'll handle it
        }
        return false;  // Allow normal navigation
    }

    CefRefPtr<CefBrowser> GetBrowser() { return browser_; }
    
    bool HasPendingPopup() const { return !pendingPopupUrl_.empty(); }
    std::string TakePendingPopupUrl() {
        std::string url = pendingPopupUrl_;
        pendingPopupUrl_.clear();
        return url;
    }

    IMPLEMENT_REFCOUNTING(BrowserClient);

private:
    CefRefPtr<BrowserRenderHandler> renderHandler_;
    CefRefPtr<CefBrowser> browser_;
};

// Function to create a new web plane (forward declaration)
void createNewWebPlane(const std::string& url, float zOffset);

// Convert screen coordinates to web page coordinates
// Returns true if the click is on the web page plane
bool screenToWebCoords(GLFWwindow* window, double screenX, double screenY, int& webX, int& webY) {
    int winWidth, winHeight;
    glfwGetWindowSize(window, &winWidth, &winHeight);
    
    // Simple 2D mapping when looking at plane head-on
    // Normalize screen coordinates to -1 to 1
    float ndcX = (2.0f * screenX / winWidth) - 1.0f;
    float ndcY = 1.0f - (2.0f * screenY / winHeight);
    
    // Check if within quad bounds (approximate)
    float halfWidth = quadWidth / 2.0f / (cameraDistance / 3.0f);
    float halfHeight = quadHeight / 2.0f / (cameraDistance / 3.0f);
    
    if (ndcX >= -halfWidth && ndcX <= halfWidth &&
        ndcY >= -halfHeight && ndcY <= halfHeight) {
        // Map to web coordinates
        webX = static_cast<int>((ndcX / halfWidth + 1.0f) * 0.5f * WEB_WIDTH);
        webY = static_cast<int>((1.0f - ndcY / halfHeight) * 0.5f * WEB_HEIGHT);
        
        // Clamp
        webX = std::max(0, std::min(WEB_WIDTH - 1, webX));
        webY = std::max(0, std::min(WEB_HEIGHT - 1, webY));
        return true;
    }
    return false;
}

// Ray-plane intersection for accurate coordinate calculation
bool rayPlaneIntersect(const glm::vec3& rayOrigin, const glm::vec3& rayDir,
                       const glm::vec3& planeCenter, const glm::vec3& planeNormal,
                       float& t, glm::vec3& intersection) {
    float denom = glm::dot(planeNormal, rayDir);
    if (std::abs(denom) < 0.0001f) return false;  // Ray is parallel to plane
    
    glm::vec3 diff = planeCenter - rayOrigin;
    t = glm::dot(diff, planeNormal) / denom;
    if (t < 0) return false;  // Plane is behind camera
    
    intersection = rayOrigin + t * rayDir;
    return true;
}

// Improved screen to web coordinates using ray casting
bool screenToWebCoordsRay(GLFWwindow* window, double screenX, double screenY, 
                          int planeIndex, int& webX, int& webY) {
    if (planeIndex < 0 || planeIndex >= (int)webPlanes.size()) return false;
    
    int winWidth, winHeight;
    glfwGetWindowSize(window, &winWidth, &winHeight);
    
    // Convert screen coords to NDC
    float ndcX = (2.0f * screenX / winWidth) - 1.0f;
    float ndcY = 1.0f - (2.0f * screenY / winHeight);
    
    // Get inverse matrices
    glm::mat4 invProj = glm::inverse(g_projection);
    glm::mat4 invView = glm::inverse(g_view);
    
    // Create ray in view space
    glm::vec4 rayClip(ndcX, ndcY, -1.0f, 1.0f);
    glm::vec4 rayEye = invProj * rayClip;
    rayEye = glm::vec4(rayEye.x, rayEye.y, -1.0f, 0.0f);
    
    // Transform to world space
    glm::vec3 rayWorld = glm::normalize(glm::vec3(invView * rayEye));
    glm::vec3 rayOrigin = glm::vec3(invView * glm::vec4(0, 0, 0, 1));
    
    // Plane properties (facing camera, at Z offset)
    auto& plane = webPlanes[planeIndex];
    glm::vec3 planeCenter(0.0f, 0.0f, plane->zOffset);
    glm::vec3 planeNormal(0.0f, 0.0f, 1.0f);  // Facing positive Z (towards camera)
    
    // Ray-plane intersection
    float t;
    glm::vec3 hitPoint;
    if (!rayPlaneIntersect(rayOrigin, rayWorld, planeCenter, planeNormal, t, hitPoint)) {
        return false;
    }
    
    // Convert hit point to web coordinates
    // Plane goes from -quadWidth/2 to +quadWidth/2 in X
    // And from -quadHeight/2 to +quadHeight/2 in Y
    float localX = hitPoint.x - plane->position.x;
    float localY = hitPoint.y - plane->position.y;
    
    float halfW = quadWidth / 2.0f;
    float halfH = quadHeight / 2.0f;
    
    if (localX < -halfW || localX > halfW || localY < -halfH || localY > halfH) {
        return false;  // Outside plane bounds
    }
    
    // Map to web coordinates (0 to WEB_WIDTH, 0 to WEB_HEIGHT)
    webX = static_cast<int>((localX + halfW) / quadWidth * WEB_WIDTH);
    webY = static_cast<int>((halfH - localY) / quadHeight * WEB_HEIGHT);  // Flip Y
    
    // Clamp
    webX = std::max(0, std::min(WEB_WIDTH - 1, webX));
    webY = std::max(0, std::min(WEB_HEIGHT - 1, webY));
    
    return true;
}

// Send mouse event to active plane's CEF browser
void sendMouseEventToActivePlane(int webX, int webY, cef_mouse_button_type_t button, bool mouseUp) {
    if (activePlaneIndex >= 0 && activePlaneIndex < (int)webPlanes.size()) {
        auto& plane = webPlanes[activePlaneIndex];
        if (plane->client && plane->client->GetBrowser()) {
            CefMouseEvent mouseEvent;
            mouseEvent.x = webX;
            mouseEvent.y = webY;
            mouseEvent.modifiers = 0;
            
            plane->client->GetBrowser()->GetHost()->SendMouseClickEvent(
                mouseEvent, button, mouseUp, 1);
        }
    }
}

void sendMouseMoveToActivePlane(int webX, int webY) {
    if (activePlaneIndex >= 0 && activePlaneIndex < (int)webPlanes.size()) {
        auto& plane = webPlanes[activePlaneIndex];
        if (plane->client && plane->client->GetBrowser()) {
            CefMouseEvent mouseEvent;
            mouseEvent.x = webX;
            mouseEvent.y = webY;
            mouseEvent.modifiers = 0;
            
            plane->client->GetBrowser()->GetHost()->SendMouseMoveEvent(mouseEvent, false);
        }
    }
}

// Find which plane was clicked (returns -1 if none)
// Checks from front to back, returns the first hit
int findClickedPlane(GLFWwindow* window, double screenX, double screenY) {
    int winWidth, winHeight;
    glfwGetWindowSize(window, &winWidth, &winHeight);
    
    // Convert screen coords to NDC
    float ndcX = (2.0f * screenX / winWidth) - 1.0f;
    float ndcY = 1.0f - (2.0f * screenY / winHeight);
    
    // Create ray
    glm::mat4 invProj = glm::inverse(g_projection);
    glm::mat4 invView = glm::inverse(g_view);
    
    glm::vec4 rayClip(ndcX, ndcY, -1.0f, 1.0f);
    glm::vec4 rayEye = invProj * rayClip;
    rayEye = glm::vec4(rayEye.x, rayEye.y, -1.0f, 0.0f);
    
    glm::vec3 rayWorld = glm::normalize(glm::vec3(invView * rayEye));
    glm::vec3 rayOrigin = glm::vec3(invView * glm::vec4(0, 0, 0, 1));
    
    int closestPlane = -1;
    float closestT = std::numeric_limits<float>::max();
    
    // Check all planes (front planes have higher zOffset, check from front to back)
    for (int i = 0; i < (int)webPlanes.size(); i++) {
        auto& plane = webPlanes[i];
        
        glm::vec3 planeCenter(plane->position.x, plane->position.y, plane->zOffset);
        glm::vec3 planeNormal(0.0f, 0.0f, 1.0f);
        
        float t;
        glm::vec3 hitPoint;
        if (rayPlaneIntersect(rayOrigin, rayWorld, planeCenter, planeNormal, t, hitPoint)) {
            // Check if hit point is within plane bounds
            float localX = hitPoint.x - plane->position.x;
            float localY = hitPoint.y - plane->position.y;
            
            float halfW = quadWidth / 2.0f;
            float halfH = quadHeight / 2.0f;
            
            if (localX >= -halfW && localX <= halfW && 
                localY >= -halfH && localY <= halfH) {
                // Found a hit - check if it's closer
                if (t < closestT) {
                    closestT = t;
                    closestPlane = i;
                }
            }
        }
    }
    
    return closestPlane;
}

// Callback functions
void framebufferSizeCallback(GLFWwindow* window, int width, int height) {
    glViewport(0, 0, width, height);
}

void scrollCallback(GLFWwindow* window, double xoffset, double yoffset) {
    if (webInteractionMode && !webPlanes.empty()) {
        // Send scroll event to active plane
        double mouseX, mouseY;
        glfwGetCursorPos(window, &mouseX, &mouseY);
        int webX, webY;
        if (screenToWebCoordsRay(window, mouseX, mouseY, activePlaneIndex, webX, webY)) {
            auto& plane = webPlanes[activePlaneIndex];
            if (plane->client && plane->client->GetBrowser()) {
                CefMouseEvent mouseEvent;
                mouseEvent.x = webX;
                mouseEvent.y = webY;
                mouseEvent.modifiers = 0;
                plane->client->GetBrowser()->GetHost()->SendMouseWheelEvent(
                    mouseEvent, 0, static_cast<int>(yoffset * 60));
                return;
            }
        }
    }
    cameraDistance -= static_cast<float>(yoffset) * 0.5f;
    if (cameraDistance < 2.0f) cameraDistance = 2.0f;
    if (cameraDistance > 20.0f) cameraDistance = 20.0f;
}

void mouseButtonCallback(GLFWwindow* window, int button, int action, int mods) {
    if (button == GLFW_MOUSE_BUTTON_LEFT) {
        if (webInteractionMode && !webPlanes.empty()) {
            double mouseX, mouseY;
            glfwGetCursorPos(window, &mouseX, &mouseY);
            
            // Find which plane was clicked
            int clickedPlane = findClickedPlane(window, mouseX, mouseY);
            
            if (clickedPlane >= 0) {
                // Switch to clicked plane if different
                if (clickedPlane != activePlaneIndex) {
                    activePlaneIndex = clickedPlane;
                    std::cout << "Switched to plane " << activePlaneIndex << std::endl;
                }
                
                // Send click event to the clicked plane
                int webX, webY;
                if (screenToWebCoordsRay(window, mouseX, mouseY, activePlaneIndex, webX, webY)) {
                    sendMouseEventToActivePlane(webX, webY, MBT_LEFT, action == GLFW_RELEASE);
                    return;
                }
            }
        }
        
        if (action == GLFW_PRESS) {
            mousePressed = true;
            glfwGetCursorPos(window, &lastMouseX, &lastMouseY);
        } else if (action == GLFW_RELEASE) {
            mousePressed = false;
        }
    }
}

void cursorPosCallback(GLFWwindow* window, double xpos, double ypos) {
    if (webInteractionMode && !webPlanes.empty()) {
        int webX, webY;
        if (screenToWebCoordsRay(window, xpos, ypos, activePlaneIndex, webX, webY)) {
            sendMouseMoveToActivePlane(webX, webY);
        }
    }
    
    if (mousePressed && !webInteractionMode) {
        if (ImGui::GetIO().WantCaptureMouse) return;
        
        float dx = static_cast<float>(xpos - lastMouseX);
        float dy = static_cast<float>(ypos - lastMouseY);
        
        rotationY += dx * 0.5f;
        rotationX += dy * 0.5f;
        
        if (rotationX > 89.0f) rotationX = 89.0f;
        if (rotationX < -89.0f) rotationX = -89.0f;
        
        lastMouseX = xpos;
        lastMouseY = ypos;
    }
}

// Convert GLFW key code to Windows virtual key code
int glfwKeyToWindowsVK(int glfwKey) {
    switch (glfwKey) {
        case GLFW_KEY_BACKSPACE: return 0x08;  // VK_BACK
        case GLFW_KEY_TAB: return 0x09;        // VK_TAB
        case GLFW_KEY_ENTER: return 0x0D;      // VK_RETURN
        case GLFW_KEY_ESCAPE: return 0x1B;     // VK_ESCAPE
        case GLFW_KEY_SPACE: return 0x20;      // VK_SPACE
        case GLFW_KEY_DELETE: return 0x2E;     // VK_DELETE
        case GLFW_KEY_LEFT: return 0x25;       // VK_LEFT
        case GLFW_KEY_UP: return 0x26;         // VK_UP
        case GLFW_KEY_RIGHT: return 0x27;      // VK_RIGHT
        case GLFW_KEY_DOWN: return 0x28;       // VK_DOWN
        case GLFW_KEY_HOME: return 0x24;       // VK_HOME
        case GLFW_KEY_END: return 0x23;        // VK_END
        case GLFW_KEY_PAGE_UP: return 0x21;    // VK_PRIOR
        case GLFW_KEY_PAGE_DOWN: return 0x22;  // VK_NEXT
        case GLFW_KEY_INSERT: return 0x2D;     // VK_INSERT
        // A-Z keys
        default:
            if (glfwKey >= GLFW_KEY_A && glfwKey <= GLFW_KEY_Z) {
                return 'A' + (glfwKey - GLFW_KEY_A);
            }
            // 0-9 keys
            if (glfwKey >= GLFW_KEY_0 && glfwKey <= GLFW_KEY_9) {
                return '0' + (glfwKey - GLFW_KEY_0);
            }
            return glfwKey;  // Return as-is for other keys
    }
}

// Show notification message
void showNotification(const std::string& msg) {
    notificationMessage = msg;
    notificationTimer = 2.0f;  // Show for 2 seconds
}

// Send keyboard events to CEF
void keyCallback(GLFWwindow* window, int key, int scancode, int action, int mods) {
    // Only process key presses
    if (action != GLFW_PRESS && action != GLFW_REPEAT) {
        // Handle key release for CEF
        if (action == GLFW_RELEASE && webInteractionMode && !webPlanes.empty() && !ImGui::GetIO().WantCaptureKeyboard) {
            if (activePlaneIndex >= 0 && activePlaneIndex < (int)webPlanes.size()) {
                auto& plane = webPlanes[activePlaneIndex];
                if (plane->client && plane->client->GetBrowser()) {
                    CefKeyEvent keyEvent;
                    keyEvent.windows_key_code = glfwKeyToWindowsVK(key);
                    keyEvent.native_key_code = scancode;
                    keyEvent.type = KEYEVENT_KEYUP;
                    keyEvent.modifiers = 0;
                    if (mods & GLFW_MOD_SHIFT) keyEvent.modifiers |= EVENTFLAG_SHIFT_DOWN;
                    if (mods & GLFW_MOD_CONTROL) keyEvent.modifiers |= EVENTFLAG_CONTROL_DOWN;
                    if (mods & GLFW_MOD_ALT) keyEvent.modifiers |= EVENTFLAG_ALT_DOWN;
                    plane->client->GetBrowser()->GetHost()->SendKeyEvent(keyEvent);
                }
            }
        }
        return;
    }
    
    // === Global shortcuts (work regardless of mode) ===
    
    // Tab: Toggle web interaction mode
    if (key == GLFW_KEY_TAB && mods == 0 && !ImGui::GetIO().WantCaptureKeyboard) {
        webInteractionMode = !webInteractionMode;
        if (webInteractionMode) {
            glfwSetCursor(window, glfwCreateStandardCursor(GLFW_HAND_CURSOR));
            showNotification("🌐 Web Mode - Click to interact");
        } else {
            glfwSetCursor(window, glfwCreateStandardCursor(GLFW_ARROW_CURSOR));
            showNotification("🎮 Camera Mode - Drag to rotate");
        }
        return;
    }
    
    // Ctrl+T: New plane
    if (key == GLFW_KEY_T && (mods & GLFW_MOD_CONTROL)) {
        createNewWebPlane("https://www.google.com", 0.0f);
        showNotification("New tab opened");
        return;
    }
    
    // Ctrl+W: Close current plane
    if (key == GLFW_KEY_W && (mods & GLFW_MOD_CONTROL)) {
        if (webPlanes.size() > 1) {
            auto& plane = webPlanes[activePlaneIndex];
            if (plane->client && plane->client->GetBrowser()) {
                plane->client->GetBrowser()->GetHost()->CloseBrowser(true);
            }
            if (plane->texture) {
                glDeleteTextures(1, &plane->texture);
            }
            webPlanes.erase(webPlanes.begin() + activePlaneIndex);
            if (activePlaneIndex >= (int)webPlanes.size()) {
                activePlaneIndex = static_cast<int>(webPlanes.size()) - 1;
            }
            showNotification("Tab closed");
        }
        return;
    }
    
    // Ctrl+Tab: Next plane
    if (key == GLFW_KEY_TAB && (mods & GLFW_MOD_CONTROL) && !(mods & GLFW_MOD_SHIFT)) {
        if (!webPlanes.empty()) {
            activePlaneIndex = (activePlaneIndex + 1) % webPlanes.size();
            showNotification("Tab " + std::to_string(activePlaneIndex + 1) + "/" + std::to_string(webPlanes.size()));
        }
        return;
    }
    
    // Ctrl+Shift+Tab: Previous plane
    if (key == GLFW_KEY_TAB && (mods & GLFW_MOD_CONTROL) && (mods & GLFW_MOD_SHIFT)) {
        if (!webPlanes.empty()) {
            activePlaneIndex = (activePlaneIndex - 1 + webPlanes.size()) % webPlanes.size();
            showNotification("Tab " + std::to_string(activePlaneIndex + 1) + "/" + std::to_string(webPlanes.size()));
        }
        return;
    }
    
    // Ctrl+L: Focus URL bar
    if (key == GLFW_KEY_L && (mods & GLFW_MOD_CONTROL)) {
        urlBarFocused = true;
        if (!webPlanes.empty() && activePlaneIndex >= 0 && activePlaneIndex < (int)webPlanes.size()) {
            strncpy(globalUrlBuffer, webPlanes[activePlaneIndex]->currentUrl.c_str(), sizeof(globalUrlBuffer) - 1);
        }
        return;
    }
    
    // F5: Refresh
    if (key == GLFW_KEY_F5 && mods == 0) {
        if (!webPlanes.empty() && activePlaneIndex >= 0 && activePlaneIndex < (int)webPlanes.size()) {
            auto& plane = webPlanes[activePlaneIndex];
            if (plane->client && plane->client->GetBrowser()) {
                plane->client->GetBrowser()->Reload();
                showNotification("Refreshing...");
            }
        }
        return;
    }
    
    // ESC: Exit web mode or close URL focus
    if (key == GLFW_KEY_ESCAPE) {
        if (urlBarFocused) {
            urlBarFocused = false;
            return;
        }
        if (webInteractionMode) {
            webInteractionMode = false;
            glfwSetCursor(window, glfwCreateStandardCursor(GLFW_ARROW_CURSOR));
            showNotification("🎮 Camera Mode");
            return;
        }
    }
    
    // Skip if ImGui wants keyboard input
    if (ImGui::GetIO().WantCaptureKeyboard) return;
    
    // Forward keys to CEF in web interaction mode
    if (webInteractionMode && !webPlanes.empty()) {
        if (activePlaneIndex >= 0 && activePlaneIndex < (int)webPlanes.size()) {
            auto& plane = webPlanes[activePlaneIndex];
            if (plane->client && plane->client->GetBrowser()) {
                CefKeyEvent keyEvent;
                keyEvent.windows_key_code = glfwKeyToWindowsVK(key);
                keyEvent.native_key_code = scancode;
                keyEvent.modifiers = 0;
                
                if (mods & GLFW_MOD_SHIFT) keyEvent.modifiers |= EVENTFLAG_SHIFT_DOWN;
                if (mods & GLFW_MOD_CONTROL) keyEvent.modifiers |= EVENTFLAG_CONTROL_DOWN;
                if (mods & GLFW_MOD_ALT) keyEvent.modifiers |= EVENTFLAG_ALT_DOWN;
                
                keyEvent.type = KEYEVENT_RAWKEYDOWN;
                plane->client->GetBrowser()->GetHost()->SendKeyEvent(keyEvent);
                
                // Also send CHAR event for backspace, enter
                if (key == GLFW_KEY_BACKSPACE || key == GLFW_KEY_ENTER) {
                    keyEvent.type = KEYEVENT_CHAR;
                    plane->client->GetBrowser()->GetHost()->SendKeyEvent(keyEvent);
                }
            }
        }
    }
}

void charCallback(GLFWwindow* window, unsigned int codepoint) {
    // Skip if ImGui wants keyboard input
    if (ImGui::GetIO().WantCaptureKeyboard) return;
    
    // Only forward chars in web interaction mode
    if (!webInteractionMode || webPlanes.empty()) return;
    if (activePlaneIndex < 0 || activePlaneIndex >= (int)webPlanes.size()) return;
    
    auto& plane = webPlanes[activePlaneIndex];
    if (!plane->client || !plane->client->GetBrowser()) return;
    
    CefKeyEvent keyEvent;
    keyEvent.type = KEYEVENT_CHAR;
    keyEvent.windows_key_code = codepoint;
    keyEvent.character = static_cast<char16_t>(codepoint);
    keyEvent.unmodified_character = static_cast<char16_t>(codepoint);
    keyEvent.modifiers = 0;
    
    plane->client->GetBrowser()->GetHost()->SendKeyEvent(keyEvent);
}
// Shader compile function
unsigned int compileShader(unsigned int type, const char* source) {
    unsigned int shader = glCreateShader(type);
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);
    
    int success;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &success);
    if (!success) {
        char infoLog[512];
        glGetShaderInfoLog(shader, 512, nullptr, infoLog);
        std::cerr << "Shader compile error: " << infoLog << std::endl;
    }
    return shader;
}

void updateWebTexture() {
    // Update textures for all planes
    for (auto& plane : webPlanes) {
        std::lock_guard<std::mutex> lock(plane->textureMutex);
        if (plane->textureNeedsUpdate && !plane->textureBuffer.empty()) {
            glBindTexture(GL_TEXTURE_2D, plane->texture);
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, WEB_WIDTH, WEB_HEIGHT,
                            GL_BGRA, GL_UNSIGNED_BYTE, plane->textureBuffer.data());
            plane->textureNeedsUpdate = false;
        }
    }
}

// Create a new web plane with the given URL
// New plane appears in front, existing planes move back
void createNewWebPlane(const std::string& url, float zOffset) {
    // Push all existing planes back
    for (auto& existingPlane : webPlanes) {
        existingPlane->zOffset -= 2.0f;  // Move back
        existingPlane->position.z = existingPlane->zOffset;
    }
    
    auto plane = std::make_shared<WebPlane>();
    plane->zOffset = 0.0f;  // New plane always at front
    plane->position = glm::vec3(0.0f, 0.0f, 0.0f);
    plane->currentUrl = url;
    strncpy(plane->urlBuffer, url.c_str(), sizeof(plane->urlBuffer) - 1);  // Initialize URL buffer
    
    // Create texture for this plane
    glGenTextures(1, &plane->texture);
    glBindTexture(GL_TEXTURE_2D, plane->texture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, WEB_WIDTH, WEB_HEIGHT, 0,
                 GL_BGRA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    
    // Create CEF browser for this plane
    plane->renderHandler = new BrowserRenderHandler();
    plane->renderHandler->SetPlane(plane.get());
    
    plane->client = new BrowserClient(plane->renderHandler);
    plane->client->SetPlane(plane.get());
    
    CefWindowInfo windowInfo;
    windowInfo.SetAsWindowless(nullptr);
    
    CefBrowserSettings browserSettings;
    browserSettings.windowless_frame_rate = 30;
    
    CefBrowserHost::CreateBrowser(windowInfo, plane->client, url, browserSettings, nullptr, nullptr);
    
    // Insert at front of list
    webPlanes.insert(webPlanes.begin(), plane);
    activePlaneIndex = 0;  // New plane is active
    
    std::cout << "Created new plane at front for: " << url << std::endl;
}

int main(int argc, char* argv[]) {
    // Initialize CEF
    CefMainArgs mainArgs(GetModuleHandle(nullptr));
    
    CefSettings settings;
    settings.windowless_rendering_enabled = true;
    settings.no_sandbox = true;
    settings.multi_threaded_message_loop = false;
    settings.external_message_pump = false;
    
    // Get executable path for subprocess (must be absolute path)
    char exePath[MAX_PATH];
    GetModuleFileNameA(nullptr, exePath, MAX_PATH);
    std::string exeDir(exePath);
    exeDir = exeDir.substr(0, exeDir.find_last_of("\\/") + 1);
    std::string subprocessPath = exeDir + "bootstrap.exe";
    CefString(&settings.browser_subprocess_path).FromString(subprocessPath);
    
    // Set cache and resources paths
    std::string cachePath = exeDir + "cache";
    CefString(&settings.cache_path).FromString(cachePath);
    CefString(&settings.resources_dir_path).FromString(exeDir);
    CefString(&settings.locales_dir_path).FromString(exeDir + "locales");
    
    // Create BrowserApp for command line processing
    CefRefPtr<BrowserApp> app = new BrowserApp();
    
    if (!CefInitialize(mainArgs, settings, app, nullptr)) {
        std::cerr << "Failed to initialize CEF!" << std::endl;
        return -1;
    }

    // Initialize GLFW
    if (!glfwInit()) {
        std::cerr << "Failed to initialize GLFW!" << std::endl;
        CefShutdown();
        return -1;
    }

    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_SAMPLES, 4);

    GLFWwindow* window = glfwCreateWindow(WINDOW_WIDTH, WINDOW_HEIGHT, 
        "3D Web Browser", nullptr, nullptr);
    if (!window) {
        std::cerr << "Failed to create window!" << std::endl;
        glfwTerminate();
        CefShutdown();
        return -1;
    }

    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);
    
    glfwSetFramebufferSizeCallback(window, framebufferSizeCallback);
    glfwSetScrollCallback(window, scrollCallback);
    glfwSetMouseButtonCallback(window, mouseButtonCallback);
    glfwSetCursorPosCallback(window, cursorPosCallback);
    glfwSetKeyCallback(window, keyCallback);
    glfwSetCharCallback(window, charCallback);

    if (!gladLoadGLLoader((GLADloadproc)glfwGetProcAddress)) {
        std::cerr << "Failed to initialize GLAD!" << std::endl;
        CefShutdown();
        return -1;
    }

    glEnable(GL_DEPTH_TEST);
    glEnable(GL_MULTISAMPLE);

    std::cout << "OpenGL Version: " << glGetString(GL_VERSION) << std::endl;
    std::cout << "GPU: " << glGetString(GL_RENDERER) << std::endl;

    // Initialize ImGui
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    ImGui::StyleColorsDark();
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 330");

    // Create shader program
    unsigned int vertexShader = compileShader(GL_VERTEX_SHADER, vertexShaderSource);
    unsigned int fragmentShader = compileShader(GL_FRAGMENT_SHADER, fragmentShaderSource);
    
    unsigned int shaderProgram = glCreateProgram();
    glAttachShader(shaderProgram, vertexShader);
    glAttachShader(shaderProgram, fragmentShader);
    glLinkProgram(shaderProgram);
    
    glDeleteShader(vertexShader);
    glDeleteShader(fragmentShader);


    // Web page quad vertices (position + texture coordinates)
    float aspectRatio = static_cast<float>(WEB_WIDTH) / WEB_HEIGHT;
    quadWidth = 2.0f * aspectRatio;  // Use global variable
    quadHeight = 2.0f;
    
    float vertices[] = {
        // Positions                    // Texture Coords
        -quadWidth/2, -quadHeight/2, 0.0f,  0.0f, 1.0f,  // bottom-left (flip Y)
         quadWidth/2, -quadHeight/2, 0.0f,  1.0f, 1.0f,  // bottom-right
         quadWidth/2,  quadHeight/2, 0.0f,  1.0f, 0.0f,  // top-right
        -quadWidth/2,  quadHeight/2, 0.0f,  0.0f, 0.0f   // top-left
    };

    unsigned int indices[] = {
        0, 1, 2,
        2, 3, 0
    };

    unsigned int VAO, VBO, EBO;
    glGenVertexArrays(1, &VAO);
    glGenBuffers(1, &VBO);
    glGenBuffers(1, &EBO);

    glBindVertexArray(VAO);
    
    glBindBuffer(GL_ARRAY_BUFFER, VBO);
    glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STATIC_DRAW);
    
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, EBO);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(indices), indices, GL_STATIC_DRAW);

    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void*)(3 * sizeof(float)));
    glEnableVertexAttribArray(1);

    // Store window for coordinate calculations
    g_window = window;
    
    // Create initial web plane
    createNewWebPlane("https://www.google.com", 0.0f);


    std::cout << "\n=== 3D Web Browser ==="         << std::endl;
    std::cout << "Tab: Toggle Camera/Web mode"      << std::endl;
    std::cout << "Ctrl+T: New tab | Ctrl+W: Close"  << std::endl;
    std::cout << "Ctrl+Tab: Switch tabs"            << std::endl;
    std::cout << "Ctrl+L: Focus URL bar | F5: Refresh" << std::endl;

    // Main loop
    while (!glfwWindowShouldClose(window)) {

        // Process CEF messages
        CefDoMessageLoopWork();

        // Update web texture from CEF render
        updateWebTexture();

        // ImGui
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        // Get window dimensions
        int winWidth, winHeight;
        glfwGetWindowSize(window, &winWidth, &winHeight);
        
        // === TOP NAVIGATION BAR ===
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(ImVec2((float)winWidth, 50));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.12f, 0.12f, 0.15f, 0.95f));
        
        ImGui::Begin("##TopBar", nullptr, 
            ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | 
            ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar);
        
        // Navigation buttons
        if (ImGui::Button("<", ImVec2(30, 30))) {
            if (!webPlanes.empty() && activePlaneIndex >= 0 && activePlaneIndex < (int)webPlanes.size()) {
                auto& plane = webPlanes[activePlaneIndex];
                if (plane->client && plane->client->GetBrowser()) {
                    plane->client->GetBrowser()->GoBack();
                }
            }
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Back (Alt+Left)");
        
        ImGui::SameLine();
        if (ImGui::Button(">", ImVec2(30, 30))) {
            if (!webPlanes.empty() && activePlaneIndex >= 0 && activePlaneIndex < (int)webPlanes.size()) {
                auto& plane = webPlanes[activePlaneIndex];
                if (plane->client && plane->client->GetBrowser()) {
                    plane->client->GetBrowser()->GoForward();
                }
            }
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Forward (Alt+Right)");
        
        ImGui::SameLine();
        if (ImGui::Button("R", ImVec2(30, 30))) {
            if (!webPlanes.empty() && activePlaneIndex >= 0 && activePlaneIndex < (int)webPlanes.size()) {
                auto& plane = webPlanes[activePlaneIndex];
                if (plane->client && plane->client->GetBrowser()) {
                    plane->client->GetBrowser()->Reload();
                }
            }
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Refresh (F5)");
        
        ImGui::SameLine();
        ImGui::SetCursorPosX(120);
        
        // URL input bar
        ImGui::PushItemWidth(winWidth - 350);
        if (urlBarFocused) {
            ImGui::SetKeyboardFocusHere();
            urlBarFocused = false;
        }
        if (ImGui::InputText("##GlobalUrl", globalUrlBuffer, sizeof(globalUrlBuffer), 
            ImGuiInputTextFlags_EnterReturnsTrue)) {
            if (!webPlanes.empty() && activePlaneIndex >= 0 && activePlaneIndex < (int)webPlanes.size()) {
                auto& plane = webPlanes[activePlaneIndex];
                if (plane->client && plane->client->GetBrowser()) {
                    std::string url = globalUrlBuffer;
                    // Add https:// if no protocol specified
                    if (url.find("://") == std::string::npos) {
                        url = "https://" + url;
                    }
                    plane->client->GetBrowser()->GetMainFrame()->LoadURL(url);
                    plane->currentUrl = url;
                }
            }
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Enter URL (Ctrl+L to focus)");
        ImGui::PopItemWidth();
        
        // Mode indicator
        ImGui::SameLine();
        ImGui::SetCursorPosX((float)winWidth - 220);
        if (webInteractionMode) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.2f, 0.6f, 0.2f, 1.0f));
            if (ImGui::Button("Web Mode", ImVec2(100, 30))) {
                webInteractionMode = false;
                glfwSetCursor(window, glfwCreateStandardCursor(GLFW_ARROW_CURSOR));
                showNotification("Camera Mode");
            }
            ImGui::PopStyleColor();
        } else {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.4f, 0.4f, 0.6f, 1.0f));
            if (ImGui::Button("Camera", ImVec2(100, 30))) {
                webInteractionMode = true;
                glfwSetCursor(window, glfwCreateStandardCursor(GLFW_HAND_CURSOR));
                showNotification("Web Mode");
            }
            ImGui::PopStyleColor();
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Toggle mode (Tab)");
        
        // New tab button
        ImGui::SameLine();
        if (ImGui::Button("+", ImVec2(30, 30))) {
            createNewWebPlane("https://www.google.com", 0.0f);
            showNotification("New tab opened");
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("New Tab (Ctrl+T)");
        
        // FPS display
        ImGui::SameLine();
        ImGui::SetCursorPosX((float)winWidth - 70);
        ImGui::Text("%.0f FPS", io.Framerate);
        
        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(2);
        
        // === LEFT SIDEBAR (Tab List) ===
        float sidebarWidth = 180;
        ImGui::SetNextWindowPos(ImVec2(0, 55));
        ImGui::SetNextWindowSize(ImVec2(sidebarWidth, (float)winHeight - 55));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.08f, 0.08f, 0.1f, 0.9f));
        
        ImGui::Begin("##Sidebar", nullptr, 
            ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | 
            ImGuiWindowFlags_NoMove);
        
        ImGui::TextColored(ImVec4(0.7f, 0.7f, 0.8f, 1.0f), "TABS (%d)", (int)webPlanes.size());
        ImGui::Separator();
        
        for (int i = 0; i < (int)webPlanes.size(); i++) {
            auto& plane = webPlanes[i];
            
            ImGui::PushID(i);
            
            // Highlight active tab
            if (i == activePlaneIndex) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.2f, 0.5f, 0.3f, 1.0f));
            } else {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.15f, 0.15f, 0.2f, 1.0f));
            }
            
            // Extract domain from URL for display
            std::string displayName = plane->currentUrl;
            size_t protoEnd = displayName.find("://");
            if (protoEnd != std::string::npos) {
                displayName = displayName.substr(protoEnd + 3);
            }
            size_t slashPos = displayName.find('/');
            if (slashPos != std::string::npos) {
                displayName = displayName.substr(0, slashPos);
            }
            if (displayName.length() > 18) {
                displayName = displayName.substr(0, 15) + "...";
            }
            
            // Tab button
            if (ImGui::Button(displayName.c_str(), ImVec2(sidebarWidth - 45, 25))) {
                activePlaneIndex = i;
                // Update global URL bar
                strncpy(globalUrlBuffer, plane->currentUrl.c_str(), sizeof(globalUrlBuffer) - 1);
            }
            
            ImGui::PopStyleColor();
            
            // Close button
            ImGui::SameLine();
            if (ImGui::Button("X", ImVec2(20, 25)) && webPlanes.size() > 1) {
                if (plane->client && plane->client->GetBrowser()) {
                    plane->client->GetBrowser()->GetHost()->CloseBrowser(true);
                }
                if (plane->texture) {
                    glDeleteTextures(1, &plane->texture);
                }
                webPlanes.erase(webPlanes.begin() + i);
                if (activePlaneIndex >= (int)webPlanes.size()) {
                    activePlaneIndex = static_cast<int>(webPlanes.size()) - 1;
                }
                ImGui::PopID();
                break;  // Exit loop since we modified vector
            }
            
            ImGui::PopID();
        }
        
        // Keyboard shortcuts help
        ImGui::SetCursorPosY((float)winHeight - 180);
        ImGui::Separator();
        ImGui::TextColored(ImVec4(0.5f, 0.5f, 0.6f, 1.0f), "SHORTCUTS");
        ImGui::TextWrapped("Tab: Mode toggle");
        ImGui::TextWrapped("Ctrl+T: New tab");
        ImGui::TextWrapped("Ctrl+W: Close tab");
        ImGui::TextWrapped("Ctrl+Tab: Next");
        ImGui::TextWrapped("F5: Refresh");
        ImGui::TextWrapped("Ctrl+L: URL bar");
        
        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
        
        // === NOTIFICATION (bottom center) ===
        if (notificationTimer > 0.0f) {
            notificationTimer -= io.DeltaTime;
            
            float alpha = std::min(1.0f, notificationTimer);
            ImGui::SetNextWindowPos(ImVec2((float)winWidth / 2 - 150, (float)winHeight - 60));
            ImGui::SetNextWindowSize(ImVec2(300, 40));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 8.0f);
            ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.1f, 0.1f, 0.15f, 0.9f * alpha));
            
            ImGui::Begin("##Notification", nullptr, 
                ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | 
                ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar |
                ImGuiWindowFlags_NoInputs);
            
            ImGui::SetCursorPosX((300 - ImGui::CalcTextSize(notificationMessage.c_str()).x) / 2);
            ImGui::SetCursorPosY(10);
            ImGui::TextColored(ImVec4(1.0f, 1.0f, 1.0f, alpha), "%s", notificationMessage.c_str());
            
            ImGui::End();
            ImGui::PopStyleColor();
            ImGui::PopStyleVar();
        }
        
        
        // Render (dark theme background)
        glClearColor(0.08f, 0.08f, 0.1f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        // Calculate camera
        float camX = cameraDistance * sin(glm::radians(rotationY)) * cos(glm::radians(rotationX));
        float camY = cameraDistance * sin(glm::radians(rotationX));
        float camZ = cameraDistance * cos(glm::radians(rotationY)) * cos(glm::radians(rotationX));
        
        glm::mat4 view = glm::lookAt(
            glm::vec3(camX, camY, camZ),
            glm::vec3(0.0f, 0.0f, 0.0f),
            glm::vec3(0.0f, 1.0f, 0.0f)
        );

        int width, height;
        glfwGetFramebufferSize(window, &width, &height);
        glm::mat4 projection = glm::perspective(
            glm::radians(45.0f),
            static_cast<float>(width) / static_cast<float>(height),
            0.1f, 100.0f
        );

        glm::mat4 model = glm::mat4(1.0f);

        glUseProgram(shaderProgram);
        glUniformMatrix4fv(glGetUniformLocation(shaderProgram, "model"), 1, GL_FALSE, glm::value_ptr(model));
        glUniformMatrix4fv(glGetUniformLocation(shaderProgram, "view"), 1, GL_FALSE, glm::value_ptr(view));
        glUniformMatrix4fv(glGetUniformLocation(shaderProgram, "projection"), 1, GL_FALSE, glm::value_ptr(projection));

        glActiveTexture(GL_TEXTURE0);
        
        // Store global matrices for ray casting
        g_view = view;
        g_projection = projection;

        // Render all web planes (back to front for proper depth ordering)
        // Planes with lower zOffset (more negative) are rendered first
        for (int i = (int)webPlanes.size() - 1; i >= 0; i--) {
            auto& plane = webPlanes[i];
            
            // Create model matrix with Z offset
            glm::mat4 planeModel = glm::translate(glm::mat4(1.0f), 
                glm::vec3(plane->position.x, plane->position.y, plane->zOffset));
            
            // Highlight active plane
            if (i == activePlaneIndex) {
                // Slightly scale up active plane
                planeModel = glm::scale(planeModel, glm::vec3(1.02f));
            }
            
            glUniformMatrix4fv(glGetUniformLocation(shaderProgram, "model"), 1, GL_FALSE, glm::value_ptr(planeModel));
            
            glBindTexture(GL_TEXTURE_2D, plane->texture);
            glUniform1i(glGetUniformLocation(shaderProgram, "webPageTexture"), 0);

            glBindVertexArray(VAO);
            glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_INT, 0);
        }
        

        // Check for pending popups and create new planes
        for (size_t idx = 0; idx < webPlanes.size(); idx++) {
            auto& plane = webPlanes[idx];
            if (plane->client && plane->client->HasPendingPopup()) {
                std::string popupUrl = plane->client->TakePendingPopupUrl();
                // New plane will appear in front, pushing others back
                createNewWebPlane(popupUrl, 0.0f);
                break;  // Only create one at a time to avoid iterator issues
            }
        }

        ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

        glfwSwapBuffers(window);
        glfwPollEvents();
    }

    // Cleanup - close all browsers
    for (auto& plane : webPlanes) {
        if (plane->client && plane->client->GetBrowser()) {
            plane->client->GetBrowser()->GetHost()->CloseBrowser(true);
        }
        if (plane->texture) {
            glDeleteTextures(1, &plane->texture);
        }
    }
    webPlanes.clear();
    
    glDeleteVertexArrays(1, &VAO);
    glDeleteBuffers(1, &VBO);
    glDeleteBuffers(1, &EBO);
    glDeleteProgram(shaderProgram);

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();

    glfwDestroyWindow(window);
    glfwTerminate();
    
    CefShutdown();

    std::cout << "Program terminated" << std::endl;
    return 0;
}
