#pragma once
#include <glad/glad.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <imnodes.h>
#include <glm/glm.hpp>
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

// entidade da cena
struct Entity {
  std::string name, script;
  glm::vec3 pos{0.f}, rot{0.f}, scl{1.f}, col{.8f, .25f, .2f};
  float metal = 0.f, rough = .5f;
};

struct EditorUI {
  std::vector<Entity> ents; int sel = 1; ImVec2 viewSize{1280, 720};
  bool reload = false, playing = true, built = false; std::string err;
  struct Link { int id, a, b; };
  std::vector<Link> links{{0, 3, 5}}; int nextLink = 1;  // INIT.out(3) -> END.in(5)

  EditorUI() {
    ImNodes::CreateContext();
    ImNodes::SetNodeGridSpacePos(1, {40, 60}); ImNodes::SetNodeGridSpacePos(4, {260, 60});
  }
  ~EditorUI() { ImNodes::DestroyContext(); }

  void draw(GLuint tex) {
    ImGuiID id = ImGui::DockSpaceOverViewport(0, ImGui::GetMainViewport());
    if (!built) { built = true; layout(id); }
    hierarchy(); inspector(); assets(); anim(); viewport(tex);
  }

  // layout inicial estilo Unity
  void layout(ImGuiID id) {
    ImGui::DockBuilderRemoveNode(id); ImGui::DockBuilderAddNode(id, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(id, ImGui::GetMainViewport()->Size);
    ImGuiID c = id, l = ImGui::DockBuilderSplitNode(c, ImGuiDir_Left, .18f, nullptr, &c);
    ImGuiID r = ImGui::DockBuilderSplitNode(c, ImGuiDir_Right, .24f, nullptr, &c);
    ImGuiID b = ImGui::DockBuilderSplitNode(c, ImGuiDir_Down, .28f, nullptr, &c);
    ImGui::DockBuilderDockWindow("Hierarquia", l); ImGui::DockBuilderDockWindow("Inspetor", r);
    ImGui::DockBuilderDockWindow("Assets", b); ImGui::DockBuilderDockWindow("Animador", b);
    ImGui::DockBuilderDockWindow("Viewport", c);
    ImGui::DockBuilderFinish(id);
  }

  void hierarchy() {
    ImGui::Begin("Hierarquia");
    for (int i = 0; i < (int)ents.size(); ++i)
      if (ImGui::Selectable((ents[i].name + "##" + std::to_string(i)).c_str(), sel == i)) sel = i;
    if (ImGui::Button("+ Cubo")) { ents.push_back({"Cubo " + std::to_string(ents.size())}); sel = (int)ents.size() - 1; }
    ImGui::End();
  }

  void inspector() {
    ImGui::Begin("Inspetor");
    if (sel >= 0 && sel < (int)ents.size()) {
      Entity& e = ents[sel]; char b[128];
      std::snprintf(b, sizeof b, "%s", e.name.c_str()); if (ImGui::InputText("Nome", b, sizeof b)) e.name = b;
      ImGui::DragFloat3("Posicao", &e.pos.x, .05f); ImGui::DragFloat3("Rotacao", &e.rot.x, .5f);
      ImGui::DragFloat3("Escala", &e.scl.x, .05f); ImGui::ColorEdit3("Cor", &e.col.x);
      ImGui::SliderFloat("Metalico", &e.metal, 0, 1); ImGui::SliderFloat("Rugosidade", &e.rough, 0, 1);
      std::snprintf(b, sizeof b, "%s", e.script.c_str()); if (ImGui::InputText("Script", b, sizeof b)) e.script = b;
      if (ImGui::Button("Recarregar script")) reload = true;
    }
    if (!err.empty()) ImGui::TextColored({1, .3f, .3f, 1}, "%s", err.c_str());
    ImGui::End();
  }

  void assets() {
    ImGui::Begin("Assets");
    std::error_code ec;
    for (auto& p : std::filesystem::directory_iterator("assets", ec)) {
      std::string s = p.path().generic_string();
      if (ImGui::Selectable(s.c_str()) && sel >= 0 && sel < (int)ents.size() && p.path().extension() == ".ns") {
        ents[sel].script = s; reload = true;  // atribui .ns à entidade selecionada
      }
    }
    ImGui::End();
  }

  // grafo INIT -> END (nós vermelhos)
  void node(int id, const char* name, int in, int out) {
    ImNodes::PushColorStyle(ImNodesCol_TitleBar, IM_COL32(200, 30, 30, 255));
    ImNodes::PushColorStyle(ImNodesCol_TitleBarHovered, IM_COL32(230, 60, 60, 255));
    ImNodes::PushColorStyle(ImNodesCol_TitleBarSelected, IM_COL32(255, 90, 90, 255));
    ImNodes::PushColorStyle(ImNodesCol_NodeBackground, IM_COL32(110, 20, 20, 255));
    ImNodes::PushColorStyle(ImNodesCol_NodeBackgroundHovered, IM_COL32(135, 30, 30, 255));
    ImNodes::PushColorStyle(ImNodesCol_NodeBackgroundSelected, IM_COL32(150, 35, 35, 255));
    ImNodes::BeginNode(id);
    ImNodes::BeginNodeTitleBar(); ImGui::TextUnformatted(name); ImNodes::EndNodeTitleBar();
    ImNodes::BeginInputAttribute(in); ImGui::TextUnformatted("entrada"); ImNodes::EndInputAttribute();
    ImNodes::BeginOutputAttribute(out); ImGui::TextUnformatted("saida"); ImNodes::EndOutputAttribute();
    ImNodes::EndNode();
    for (int i = 0; i < 6; ++i) ImNodes::PopColorStyle();
  }

  void anim() {
    ImGui::Begin("Animador");
    ImNodes::BeginNodeEditor();
    node(1, "INIT", 2, 3); node(4, "END", 5, 6);
    for (auto& l : links) ImNodes::Link(l.id, l.a, l.b);
    ImNodes::EndNodeEditor();
    int a, b, h;
    if (ImNodes::IsLinkCreated(&a, &b)) links.push_back({nextLink++, a, b});
    if (ImNodes::IsLinkHovered(&h) && ImGui::IsKeyPressed(ImGuiKey_Delete))  // Del remove link
      std::erase_if(links, [&](const Link& l) { return l.id == h; });
    ImGui::End();
  }

  void viewport(GLuint tex) {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    ImGui::Begin("Viewport"); ImGui::PopStyleVar();
    ImGui::Checkbox("Play", &playing);
    ImVec2 s = ImGui::GetContentRegionAvail(); viewSize = {std::max(s.x, 1.f), std::max(s.y, 1.f)};
    ImGui::Image((ImTextureID)(intptr_t)tex, viewSize, {0, 1}, {1, 0});
    ImGui::End();
  }
};