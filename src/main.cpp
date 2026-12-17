#include <glad/glad.h>
#include <GLFW/glfw3.h>
#include <glm/gtc/matrix_transform.hpp>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#include <Jolt/Jolt.h>
#include <Jolt/RegisterTypes.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <unordered_map>
#include "EditorUI.hpp"
#include "NekoScriptParser.hpp"

// ---------- Física (Jolt: estrutura base) ----------
namespace phys {
using namespace JPH;
namespace Lay { constexpr ObjectLayer Static = 0, Moving = 1; constexpr BroadPhaseLayer BStatic(0), BMoving(1); }
struct BPI : BroadPhaseLayerInterface {
  uint GetNumBroadPhaseLayers() const override { return 2; }
  BroadPhaseLayer GetBroadPhaseLayer(ObjectLayer l) const override { return l == Lay::Static ? Lay::BStatic : Lay::BMoving; }
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
  const char* GetBroadPhaseLayerName(BroadPhaseLayer) const override { return "L"; }
#endif
};
struct OVB : ObjectVsBroadPhaseLayerFilter {
  bool ShouldCollide(ObjectLayer a, BroadPhaseLayer b) const override { return a == Lay::Static ? b == Lay::BMoving : true; }
};
struct OVO : ObjectLayerPairFilter {
  bool ShouldCollide(ObjectLayer a, ObjectLayer b) const override { return a == Lay::Moving || b == Lay::Moving; }
};
inline void boot() { RegisterDefaultAllocator(); Factory::sInstance = new Factory(); RegisterTypes(); }
inline void shutdown() { UnregisterTypes(); delete Factory::sInstance; Factory::sInstance = nullptr; }
struct World {
  TempAllocatorImpl tmp{10 * 1024 * 1024};
  JobSystemThreadPool jobs{cMaxPhysicsJobs, cMaxPhysicsBarriers, -1};
  BPI bpi; OVB ovb; OVO ovo; PhysicsSystem sys;
  World() {
    sys.Init(1024, 0, 1024, 1024, bpi, ovb, ovo);
    sys.GetBodyInterface().CreateAndAddBody(  // piso estático
      BodyCreationSettings(new BoxShape(Vec3(10, 0.1f, 10)), RVec3(0, -0.1f, 0), Quat::sIdentity(), EMotionType::Static, Lay::Static),
      EActivation::DontActivate);
  }
  void step(float dt) { sys.Update(dt, 1, &tmp, &jobs); }
};
}

// ---------- Shaders ----------
static const char* kDepthVS = R"(#version 460 core
layout(location=0) in vec3 p; uniform mat4 lvp, model;
void main(){ gl_Position = lvp * model * vec4(p,1); })";
static const char* kDepthFS = R"(#version 460 core
void main(){})";
static const char* kPbrVS = R"(#version 460 core
layout(location=0) in vec3 p; layout(location=1) in vec3 n;
uniform mat4 vp, lvp, model; out vec3 wp; out vec3 N; out vec4 lp;
void main(){ vec4 w = model * vec4(p,1); wp = w.xyz; N = mat3(transpose(inverse(model))) * n; lp = lvp * w; gl_Position = vp * w; })";
static const char* kPbrFS = R"(#version 460 core
in vec3 wp; in vec3 N; in vec4 lp; out vec4 o;
uniform vec3 cam, albedo, ldir; uniform float metal, rough; uniform sampler2DShadow sm;
const float PI = 3.14159265;
float shadow(){ // PCF 3x3
  vec3 c = lp.xyz / lp.w * .5 + .5; if(c.z > 1.) return 1.;
  vec2 t = 1. / vec2(textureSize(sm, 0)); float s = 0.;
  for(int x=-1;x<=1;++x) for(int y=-1;y<=1;++y) s += texture(sm, vec3(c.xy + vec2(x,y)*t, c.z - .002));
  return s / 9.; }
void main(){ // Cook-Torrance GGX
  float r = max(rough, .05);
  vec3 n = normalize(N), v = normalize(cam - wp), l = normalize(-ldir), h = normalize(v + l);
  float a2 = pow(r, 4.), nh = max(dot(n,h),0.), nl = max(dot(n,l),0.), nv = max(dot(n,v),1e-4);
  float d = nh*nh*(a2-1.)+1.; float D = a2 / (PI*d*d);
  float k = (r+1.)*(r+1.)/8.; float G = (nl/(nl*(1.-k)+k)) * (nv/(nv*(1.-k)+k));
  vec3 F0 = mix(vec3(.04), albedo, metal); vec3 F = F0 + (1.-F0)*pow(1.-max(dot(h,v),0.), 5.);
  vec3 spec = D*G*F / (4.*nv*max(nl,1e-4)); vec3 kd = (1.-F)*(1.-metal);
  vec3 c = (kd*albedo/PI + spec) * 3. * nl * shadow() + albedo * .05;
  o = vec4(pow(c/(c+1.), vec3(1./2.2)), 1.); })";

static GLuint makeProg(const char* vs, const char* fs) {
  auto comp = [](GLenum t, const char* s) {
    GLuint h = glCreateShader(t); glShaderSource(h, 1, &s, nullptr); glCompileShader(h);
    char l[1024]{}; glGetShaderInfoLog(h, 1024, nullptr, l); if (*l) puts(l); return h; };
  GLuint p = glCreateProgram(), a = comp(GL_VERTEX_SHADER, vs), b = comp(GL_FRAGMENT_SHADER, fs);
  glAttachShader(p, a); glAttachShader(p, b); glLinkProgram(p); return p;
}

int main() {
  glfwInit();
  glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4); glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
  glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
  GLFWwindow* w = glfwCreateWindow(1600, 900, "NekoEngine", nullptr, nullptr);
  glfwMakeContextCurrent(w); glfwSwapInterval(1);
  gladLoadGLLoader((GLADloadproc)glfwGetProcAddress);

  IMGUI_CHECKVERSION(); ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO(); io.ConfigFlags |= ImGuiConfigFlags_DockingEnable; io.IniFilename = nullptr;
  ImGui::StyleColorsDark();
  ImGui_ImplGlfw_InitForOpenGL(w, true); ImGui_ImplOpenGL3_Init("#version 460");
  phys::boot();
  {
    phys::World pw; EditorUI ui;
    Entity floor{"Piso"}; floor.pos = {0, -0.1f, 0}; floor.scl = {20, 0.2f, 20}; floor.col = {0.35f, 0.35f, 0.4f};
    Entity player{"Jogador", "assets/jogador.ns"}; player.pos = {0, 0.5f, 0};
    ui.ents = {floor, player};

    // cubo: 6 faces, pos+normal
    std::vector<float> v;
    for (int f = 0; f < 6; ++f) {
      glm::vec3 n(0.f); n[f % 3] = f < 3 ? 1.f : -1.f;
      glm::vec3 u(n.z, n.x, n.y), t = glm::cross(n, u);
      auto P = [&](float a, float b) { glm::vec3 p = .5f * (n + a * u + b * t); v.insert(v.end(), {p.x, p.y, p.z, n.x, n.y, n.z}); };
      P(-1, -1); P(1, -1); P(1, 1); P(-1, -1); P(1, 1); P(-1, 1);
    }
    GLuint vao, vbo;
    glCreateVertexArrays(1, &vao); glCreateBuffers(1, &vbo);
    glNamedBufferStorage(vbo, v.size() * sizeof(float), v.data(), 0);
    glVertexArrayVertexBuffer(vao, 0, vbo, 0, 24);
    for (int i = 0; i < 2; ++i) {
      glEnableVertexArrayAttrib(vao, i); glVertexArrayAttribFormat(vao, i, 3, GL_FLOAT, GL_FALSE, i * 12); glVertexArrayAttribBinding(vao, i, 0);
    }

    GLuint pbr = makeProg(kPbrVS, kPbrFS), dep = makeProg(kDepthVS, kDepthFS);

    // shadow map 2048²
    const int SM = 2048; GLuint sd, sfb;
    glGenTextures(1, &sd); glBindTexture(GL_TEXTURE_2D, sd);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT32F, SM, SM, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
    float bc[4] = {1, 1, 1, 1}; glTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, bc);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    glGenFramebuffers(1, &sfb); glBindFramebuffer(GL_FRAMEBUFFER, sfb);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, sd, 0);
    glDrawBuffer(GL_NONE); glReadBuffer(GL_NONE);

    // FBO do viewport (redimensionável)
    GLuint fb = 0, ct = 0, rb = 0; int fw = 0, fh = 0;
    auto resize = [&](int W, int H) {
      if (W == fw && H == fh) return; fw = W; fh = H;
      if (fb) { glDeleteFramebuffers(1, &fb); glDeleteTextures(1, &ct); glDeleteRenderbuffers(1, &rb); }
      glGenFramebuffers(1, &fb); glBindFramebuffer(GL_FRAMEBUFFER, fb);
      glGenTextures(1, &ct); glBindTexture(GL_TEXTURE_2D, ct);
      glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, W, H, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
      glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, ct, 0);
      glGenRenderbuffers(1, &rb); glBindRenderbuffer(GL_RENDERBUFFER, rb);
      glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, W, H);
      glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, rb);
    };

    // desenha entidades com o programa p
    auto draw = [&](GLuint p, bool mat) {
      glBindVertexArray(vao);
      for (auto& e : ui.ents) {
        glm::mat4 m = glm::translate(glm::mat4(1.f), e.pos);
        m = glm::rotate(m, glm::radians(e.rot.y), {0, 1, 0});
        m = glm::rotate(m, glm::radians(e.rot.x), {1, 0, 0});
        m = glm::rotate(m, glm::radians(e.rot.z), {0, 0, 1});
        m = glm::scale(m, e.scl);
        glUniformMatrix4fv(glGetUniformLocation(p, "model"), 1, GL_FALSE, &m[0][0]);
        if (mat) {
          glUniform3fv(glGetUniformLocation(p, "albedo"), 1, &e.col.x);
          glUniform1f(glGetUniformLocation(p, "metal"), e.metal);
          glUniform1f(glGetUniformLocation(p, "rough"), e.rough);
        }
        glDrawArrays(GL_TRIANGLES, 0, 36);
      }
    };

    std::unordered_map<std::string, neko::Script> cache;
    glEnable(GL_DEPTH_TEST);
    double last = glfwGetTime();
    while (!glfwWindowShouldClose(w)) {
      glfwPollEvents();
      double now = glfwGetTime(); float dt = std::min(float(now - last), 0.1f); last = now;

      // scripts + física
      if (ui.reload) { cache.clear(); ui.reload = false; ui.err.clear(); }
      if (ui.playing) {
        try {
          for (auto& e : ui.ents) {
            if (e.script.empty()) continue;
            auto it = cache.find(e.script);
            if (it == cache.end()) it = cache.emplace(e.script, neko::Script::load(e.script)).first;
            neko::Ctx c{.dt = dt, .pos = &e.pos.x, .rot = &e.rot.x,
                        .key = [&](char k) { return glfwGetKey(w, k) == GLFW_PRESS; }};
            it->second.tick(c);
          }
        } catch (std::exception& x) { ui.err = x.what(); ui.playing = false; }
        pw.step(dt);
      }

      // render 3D -> FBO
      resize(std::max(1, (int)ui.viewSize.x), std::max(1, (int)ui.viewSize.y));
      glm::vec3 ld = glm::normalize(glm::vec3(-.4f, -1.f, -.3f)), cam(7, 6, 9);
      glm::mat4 lvp = glm::ortho(-15.f, 15.f, -15.f, 15.f, 1.f, 50.f) * glm::lookAt(-ld * 20.f, glm::vec3(0), glm::vec3(0, 1, 0));
      glm::mat4 vp = glm::perspective(glm::radians(50.f), (float)fw / fh, .1f, 100.f) * glm::lookAt(cam, glm::vec3(0), glm::vec3(0, 1, 0));

      glBindFramebuffer(GL_FRAMEBUFFER, sfb); glViewport(0, 0, SM, SM); glClear(GL_DEPTH_BUFFER_BIT);
      glUseProgram(dep); glUniformMatrix4fv(glGetUniformLocation(dep, "lvp"), 1, GL_FALSE, &lvp[0][0]);
      draw(dep, false);

      glBindFramebuffer(GL_FRAMEBUFFER, fb); glViewport(0, 0, fw, fh);
      glClearColor(.1f, .11f, .13f, 1); glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
      glUseProgram(pbr);
      glUniformMatrix4fv(glGetUniformLocation(pbr, "vp"), 1, GL_FALSE, &vp[0][0]);
      glUniformMatrix4fv(glGetUniformLocation(pbr, "lvp"), 1, GL_FALSE, &lvp[0][0]);
      glUniform3fv(glGetUniformLocation(pbr, "cam"), 1, &cam.x);
      glUniform3fv(glGetUniformLocation(pbr, "ldir"), 1, &ld.x);
      glUniform1i(glGetUniformLocation(pbr, "sm"), 0); glBindTextureUnit(0, sd);
      draw(pbr, true);

      // UI
      glBindFramebuffer(GL_FRAMEBUFFER, 0);
      ImGui_ImplOpenGL3_NewFrame(); ImGui_ImplGlfw_NewFrame(); ImGui::NewFrame();
      ui.draw(ct);
      ImGui::Render();
      int dw, dh; glfwGetFramebufferSize(w, &dw, &dh); glViewport(0, 0, dw, dh);
      glClearColor(.08f, .08f, .08f, 1); glClear(GL_COLOR_BUFFER_BIT);
      ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
      glfwSwapBuffers(w);
    }
  }
  phys::shutdown();
  ImGui_ImplOpenGL3_Shutdown(); ImGui_ImplGlfw_Shutdown(); ImGui::DestroyContext();
  glfwTerminate();
}