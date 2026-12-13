#include "windows.h"

#include "d3d9.h"
#include "d3dx9.h"
#include "CFrame.h"
#include "DirShow.h"
#include "MeshManager.h"
#include "NewApp.h"
#include "ObjectManager.h"
#include "ResourceControl.h"
#include "SControl.h"
#include "SControlContainer.h"
#include "TextureManager.h"
#include "TimerManager.h"
#include "TMEffectSWSwing.h"
#include "TMGlobal.h"
#include "TMFieldScene.h"
#include "TMHuman.h"
#include "TMScene.h"
#include "TMSelectCharScene.h"
#include "TMSelectServerScene.h"
#include "TMSkinMesh.h"
#include "WydMProtocol.h"
#include "compat_utf8.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <string>

#if defined(__EMSCRIPTEN__)
#include <emscripten/console.h>
#endif

bool CheckOS();
char ReadNameFiltraDataBase();
char ReadChatFiltraDataBase();

extern char g_szOS[3];
extern ObjectManager* g_pObjectManager;
extern NewApp* g_pApp;
extern char g_pServerList[MAX_SERVERGROUP][MAX_SERVERNUMBER][64];
extern "C" void wyd_wasm_set_direct_state_request(int active);

// Real client entrypoint from Projects/TMProject/NewApp.cpp
int APIENTRY wWinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPWSTR lpCmdLine, int nCmdShow);

namespace {

NewApp* g_wyd_app = nullptr;
MSG g_wyd_msg{};
bool g_wyd_msg_initialized = false;
bool g_wyd_boot_in_progress = false;
unsigned int g_wyd_compare_present_state_sequence = 0;
bool g_wyd_compare_present_game_state_valid = false;
int g_wyd_compare_present_game_state = 0;
bool g_wyd_compare_present_scene_type_valid = false;
int g_wyd_compare_present_scene_type = 0;

constexpr unsigned int kWydMkShift = 0x0004u;
constexpr unsigned int kWydMkControl = 0x0008u;

void WydBootLog(const char* msg) {
#if defined(__EMSCRIPTEN__)
  emscripten_console_log(msg ? msg : "(null)");
#else
  std::fprintf(stderr, "%s\n", msg ? msg : "(null)");
#endif
}

void WydResetComparePresentState() {
  g_wyd_compare_present_state_sequence = 0;
  g_wyd_compare_present_game_state_valid = false;
  g_wyd_compare_present_game_state = 0;
  g_wyd_compare_present_scene_type_valid = false;
  g_wyd_compare_present_scene_type = 0;
}

}  // namespace

extern "C" void wyd_dinput_mouse_event(unsigned int msg, unsigned int wParam, int x, int y, int wheel_delta);
extern "C" void wyd_dinput_key_event(unsigned int msg, unsigned int key);

extern "C" int wyd_mouse_event(unsigned int msg, unsigned int wParam, int x, int y, int wheel_delta) {
  wyd_dinput_mouse_event(msg, wParam, x, y, wheel_delta);

  if (!g_wyd_app || !g_pEventTranslator) return 0;

  g_pEventTranslator->m_bShift = (wParam & kWydMkShift) ? 1 : 0;
  g_pEventTranslator->m_bCtrl = (wParam & kWydMkControl) ? 1 : 0;

  // Keep the browser on the same source path as the native client: the
  // Win32 message updates cursor/control state where the original MsgProc
  // handles it, while button presses are observed once through DirectInput
  // during ReadInputEventData. Calling OnMouseEvent here as well duplicates
  // a click in scenes which consume both paths.
  g_wyd_app->MsgProc(
      g_wyd_app->m_hWnd,
      msg,
      static_cast<DWORD>(wParam),
      static_cast<int>(
          MAKELONG(static_cast<WORD>(x), static_cast<WORD>(y))));

  return 1;
}

extern "C" int wyd_key_event(unsigned int msg, unsigned int wParam, int lParam) {
  wyd_dinput_key_event(msg, wParam);
  if (!g_wyd_app) return 0;
  return static_cast<int>(
      g_wyd_app->MsgProc(g_wyd_app->m_hWnd, msg, static_cast<WPARAM>(wParam), lParam));
}

static bool WydControlEffectivelyInteractive(
    const SControlContainer* controls,
    const SControl* control) {
  if (!controls || !control) return false;

  const TreeNode* node = control;
  while (node) {
    const auto* current = static_cast<const SControl*>(node);
    if (!current->m_bVisible || !current->m_bEnable) return false;
    if (current == controls->m_pControlRoot) return true;
    node = node->m_pTop;
  }
  return false;
}

extern "C" int wyd_text_input_active() {
  if (!g_pObjectManager) return 0;

  TMScene* scene = g_pObjectManager->GetCurrentScene();
  SControlContainer* controls = scene ? scene->GetCtrlContainer() : nullptr;
  SControl* focus = controls ? controls->m_pFocusControl : nullptr;
  return focus &&
         focus->m_eCtrlType == CONTROL_TYPE::CTRL_TYPE_EDITABLETEXT &&
         focus->m_bFocused &&
         WydControlEffectivelyInteractive(controls, focus);
}

extern "C" const char* wyd_text_input_value() {
  static const char empty[] = "";
  if (!wyd_text_input_active()) return empty;

  TMScene* scene = g_pObjectManager->GetCurrentScene();
  SControlContainer* controls = scene ? scene->GetCtrlContainer() : nullptr;
  SControl* focus = controls ? controls->m_pFocusControl : nullptr;
  return focus ? static_cast<SEditableText*>(focus)->GetText() : empty;
}

extern "C" int wyd_text_input_append_utf8(const char* utf8) {
  if (!utf8 || !*utf8 || !wyd_text_input_active()) return 0;

  TMScene* scene = g_pObjectManager->GetCurrentScene();
  SControlContainer* controls = scene ? scene->GetCtrlContainer() : nullptr;
  SControl* focus = controls ? controls->m_pFocusControl : nullptr;
  if (!focus) return 0;

  auto* edit = static_cast<SEditableText*>(focus);
  const size_t max_bytes = std::min<size_t>(
      edit->m_nMaxStringLen > 0 ? edit->m_nMaxStringLen : (sizeof(edit->m_strText) - 1),
      sizeof(edit->m_strText) - 1);
  std::string combined(edit->m_strText);
  combined.append(utf8);
  const std::string safe = wyd_compat::Utf8SafeTruncate(combined.c_str(), max_bytes);
  std::memset(edit->m_strText, 0, sizeof(edit->m_strText));
  if (!safe.empty()) {
    std::memcpy(edit->m_strText, safe.data(), safe.size());
  }
  edit->m_strComposeText[0] = '\0';
  edit->Update();
  return 1;
}

extern "C" int wyd_boot_client(int fullscreen) {
  if (g_wyd_boot_in_progress) {
    WydBootLog("[wyd_boot] already in progress");
    return 0;
  }
  g_wyd_boot_in_progress = true;
  WydBootLog("[wyd_boot] begin");

  if (g_wyd_app) {
    g_wyd_boot_in_progress = false;
    return 1;
  }

  WydResetComparePresentState();

  WydBootLog("[wyd_boot] os-check");
  if (CheckOS()) {
    std::sprintf(g_szOS, "98");
  } else {
    std::sprintf(g_szOS, "NT");
  }

  WydBootLog("[wyd_boot] read-name-filter");
  if (!ReadNameFiltraDataBase()) {
    WydBootLog("[wyd_boot] read-name-filter failed");
    g_wyd_boot_in_progress = false;
    return 0;
  }
  WydBootLog("[wyd_boot] read-chat-filter");
  if (!ReadChatFiltraDataBase()) {
    WydBootLog("[wyd_boot] read-chat-filter failed");
    g_wyd_boot_in_progress = false;
    return 0;
  }

  WydBootLog("[wyd_boot] new NewApp");
  g_wyd_app = new NewApp();
  if (!g_wyd_app) {
    WydBootLog("[wyd_boot] new NewApp failed");
    g_wyd_boot_in_progress = false;
    return 0;
  }

  const int full = fullscreen ? 1 : 0;
  WydBootLog("[wyd_boot] Initialize");
  if (!g_wyd_app->Initialize(reinterpret_cast<HINSTANCE>(1), full)) {
    WydBootLog("[wyd_boot] Initialize failed");
    delete g_wyd_app;
    g_wyd_app = nullptr;
    g_wyd_boot_in_progress = false;
    return 0;
  }

  WydBootLog("[wyd_boot] initialize message");
  PeekMessage(&g_wyd_msg, 0, 0, 0, 0);
  g_wyd_msg_initialized = true;
  g_wyd_boot_in_progress = false;
  WydBootLog("[wyd_boot] success");
  return 1;
}

extern "C" int wyd_tick_client() {
  if (!g_wyd_app) return -1;
  if (!g_wyd_msg_initialized) {
    PeekMessage(&g_wyd_msg, 0, 0, 0, 0);
    g_wyd_msg_initialized = true;
  }

  return static_cast<int>(g_wyd_app->RunTick(&g_wyd_msg));
}

extern "C" int wyd_render_client() {
  if (!g_wyd_app || !g_pObjectManager || !g_pCurrentScene) return -1;
  return SUCCEEDED(g_wyd_app->RenderScene()) ? 1 : 0;
}

extern "C" int wyd_shutdown_client() {
  if (!g_wyd_app) return 0;

  g_wyd_app->Finalize();
  delete g_wyd_app;
  g_wyd_app = nullptr;
  g_wyd_msg_initialized = false;
  std::memset(&g_wyd_msg, 0, sizeof(g_wyd_msg));
  return 1;
}

extern "C" int wyd_get_game_state() {
  if (!g_pObjectManager) return static_cast<int>(ObjectManager::TM_GAME_STATE::TM_NONE_STATE);
  return static_cast<int>(g_pObjectManager->m_eCurrentState);
}

extern "C" void wyd_compare_latch_present_state() {
  g_wyd_compare_present_game_state_valid = g_pObjectManager != nullptr;
  if (g_pObjectManager) {
    g_wyd_compare_present_game_state =
        static_cast<int>(g_pObjectManager->m_eCurrentState);
  }

  g_wyd_compare_present_scene_type_valid = g_pCurrentScene != nullptr;
  if (g_pCurrentScene) {
    g_wyd_compare_present_scene_type =
        static_cast<int>(g_pCurrentScene->m_eSceneType);
  }

  g_wyd_compare_present_state_sequence += 1;
}

extern "C" unsigned int wyd_compare_present_state_sequence() {
  return g_wyd_compare_present_state_sequence;
}

extern "C" int wyd_compare_present_game_state_valid() {
  return g_wyd_compare_present_game_state_valid ? 1 : 0;
}

extern "C" int wyd_compare_present_game_state() {
  return g_wyd_compare_present_game_state;
}

extern "C" int wyd_compare_present_scene_type_valid() {
  return g_wyd_compare_present_scene_type_valid ? 1 : 0;
}

extern "C" int wyd_compare_present_scene_type() {
  return g_wyd_compare_present_scene_type;
}

extern "C" int wyd_cursor_visible() {
  return g_pCursor && g_pCursor->m_bVisible ? 1 : 0;
}

extern "C" int wyd_set_game_state(int state) {
  if (!g_pObjectManager) return 0;
  if (state < static_cast<int>(ObjectManager::TM_GAME_STATE::TM_NONE_STATE) ||
      state > static_cast<int>(ObjectManager::TM_GAME_STATE::TM_FIELD2_STATE)) {
    return 0;
  }
  if (static_cast<int>(g_pObjectManager->m_eCurrentState) != state) {
    // Direct harness navigation can bypass the original transition packet
    // that invalidates the cached BGM index. Let the destination scene choose
    // and start its official track again.
    DS_SOUND_MANAGER::m_nMusicIndex = -1;
  }
  wyd_wasm_set_direct_state_request(1);
  g_pObjectManager->SetCurrentState(static_cast<ObjectManager::TM_GAME_STATE>(state));
  wyd_wasm_set_direct_state_request(0);
  return 1;
}

extern "C" int wyd_selchar_initialized() {
  if (!g_pObjectManager) return 0;
  TMScene* scene = g_pObjectManager->GetCurrentScene();
  return scene && scene->GetSceneType() == ESCENE_TYPE::ESCENE_SELCHAR ? 1 : 0;
}

extern "C" int wyd_selchar_char_count() {
  if (!g_pObjectManager) return 0;
  int count = 0;
  for (int i = 0; i < 4; ++i) {
    if (g_pObjectManager->m_stSelCharData.MobName[i][0] != 0) ++count;
  }
  return count;
}

extern "C" int wyd_selchar_human_present(int slot) {
  if (!g_pObjectManager || slot < 0 || slot >= 4) return 0;
  TMScene* scene = g_pObjectManager->GetCurrentScene();
  if (!scene || scene->GetSceneType() != ESCENE_TYPE::ESCENE_SELCHAR) return 0;
  auto* sel_char = static_cast<TMSelectCharScene*>(scene);
  return sel_char->m_pHuman[slot] != nullptr ? 1 : 0;
}

extern "C" const char* wyd_selchar_name(int slot) {
  static char empty[1] = {0};
  if (!g_pObjectManager || slot < 0 || slot >= 4) return empty;
  return g_pObjectManager->m_stSelCharData.MobName[slot];
}

static TMHuman* WydSelectCharSampleHuman(int slot) {
  if (!g_pObjectManager || slot < 0 || slot >= TMSelectCharScene::kCreateClassCount) return nullptr;
  TMScene* scene = g_pObjectManager->GetCurrentScene();
  if (!scene || scene->GetSceneType() != ESCENE_TYPE::ESCENE_SELCHAR) return nullptr;
  return static_cast<TMSelectCharScene*>(scene)->m_pSampleHuman[slot];
}

static int WydCountFrameMeshes(CFrame* frame) {
  int count = 0;
  for (CFrame* node = frame; node; node = node->m_pSibling) {
    if (node->m_pMesh) ++count;
    if (node->m_pFirstChild) count += WydCountFrameMeshes(node->m_pFirstChild);
  }
  return count;
}

extern "C" int wyd_selchar_sample_present(int slot) {
  return WydSelectCharSampleHuman(slot) ? 1 : 0;
}

extern "C" int wyd_selchar_sample_skin_present(int slot) {
  TMHuman* human = WydSelectCharSampleHuman(slot);
  return human && human->m_pSkinMesh ? 1 : 0;
}

extern "C" int wyd_selchar_sample_visible(int slot) {
  TMHuman* human = WydSelectCharSampleHuman(slot);
  return human ? static_cast<int>(human->m_bVisible) : 0;
}

extern "C" float wyd_selchar_sample_x(int slot) {
  TMHuman* human = WydSelectCharSampleHuman(slot);
  return human ? human->m_vecPosition.x : 0.0f;
}

extern "C" float wyd_selchar_sample_y(int slot) {
  TMHuman* human = WydSelectCharSampleHuman(slot);
  return human ? human->m_vecPosition.y : 0.0f;
}

extern "C" float wyd_selchar_sample_height(int slot) {
  TMHuman* human = WydSelectCharSampleHuman(slot);
  return human ? human->m_fHeight : 0.0f;
}

extern "C" int wyd_selchar_sample_animation(int slot) {
  TMHuman* human = WydSelectCharSampleHuman(slot);
  return human && human->m_pSkinMesh ? human->m_pSkinMesh->m_nAniIndex : -1;
}

extern "C" int wyd_selchar_sample_mesh_type(int slot) {
  TMHuman* human = WydSelectCharSampleHuman(slot);
  return human ? human->m_nSkinMeshType : -1;
}

extern "C" int wyd_selchar_sample_mesh_generated(int slot) {
  TMHuman* human = WydSelectCharSampleHuman(slot);
  return human && human->m_pSkinMesh ? human->m_pSkinMesh->m_bMeshGenerated : 0;
}

extern "C" int wyd_selchar_sample_frame_meshes(int slot) {
  TMHuman* human = WydSelectCharSampleHuman(slot);
  return human && human->m_pSkinMesh ? WydCountFrameMeshes(human->m_pSkinMesh->m_pRoot) : 0;
}

extern "C" int wyd_selchar_sample_bone_animation(int slot) {
  TMHuman* human = WydSelectCharSampleHuman(slot);
  return human && human->m_pSkinMesh ? human->m_pSkinMesh->m_nBoneAniIndex : -1;
}

extern "C" int wyd_selchar_sample_look_mesh(int slot, int part) {
  TMHuman* human = WydSelectCharSampleHuman(slot);
  if (!human || part < 0 || part >= 8) return -1;
  const short* look = reinterpret_cast<const short*>(&human->m_stLookInfo);
  return static_cast<int>(look[part * 2]);
}

extern "C" int wyd_selchar_sample_look_skin(int slot, int part) {
  TMHuman* human = WydSelectCharSampleHuman(slot);
  if (!human || part < 0 || part >= 8) return -1;
  const short* look = reinterpret_cast<const short*>(&human->m_stLookInfo);
  return static_cast<int>(look[part * 2 + 1]);
}

extern "C" int wyd_skin_animation_num_parts(int bone_animation) {
  if (bone_animation < 0 || bone_animation >= MAX_BONE_ANIMATION_LIST) return -1;
  return static_cast<int>(MeshManager::m_BoneAnimationList[bone_animation].numParts);
}

extern "C" int wyd_skin_animation_num_bones(int bone_animation) {
  if (bone_animation < 0 || bone_animation >= MAX_BONE_ANIMATION_LIST) return -1;
  return static_cast<int>(MeshManager::m_BoneAnimationList[bone_animation].numBone);
}

extern "C" const char* wyd_serverlist_entry(int group, int index) {
  static char empty[1] = {0};
  if (group < 0 || group >= MAX_SERVERGROUP || index < 0 || index >= MAX_SERVERNUMBER) return empty;
  return g_pServerList[group][index];
}

extern "C" int wyd_debug_selectserver_login(const char* account, const char* password, const char* host) {
  if (!g_pObjectManager || !g_pApp || !account || !password) return 0;
  TMScene* scene = g_pObjectManager->GetCurrentScene();
  if (!scene || scene->GetSceneType() != ESCENE_TYPE::ESCENE_SELECT_SERVER) return 0;

  auto* select_server = static_cast<TMSelectServerScene*>(scene);
  if (!select_server->m_pEditID || !select_server->m_pEditPW || !select_server->m_pLoginPanel ||
      !select_server->m_pLoginBtns[0]) {
    return 0;
  }

  if (host && host[0]) {
    std::snprintf(g_pApp->m_szServerIP, sizeof(g_pApp->m_szServerIP), "%s", host);
  }
  if (!g_pApp->m_szServerIP[0]) return 0;

  char account_buf[16] = {0};
  char password_buf[16] = {0};
  std::snprintf(account_buf, sizeof(account_buf), "%s", account);
  std::snprintf(password_buf, sizeof(password_buf), "%s", password);

  select_server->m_pEditID->SetText(account_buf);
  select_server->m_pEditPW->SetText(password_buf);
  select_server->m_pLoginPanel->SetVisible(1);
  select_server->m_pLoginBtns[0]->SetVisible(1);
  select_server->m_pLoginBtns[0]->SetEnable(1);
  static_cast<SControl*>(select_server->m_pEditPW)->SetEnable(1);
  select_server->m_cLogin = 1;
  if (g_pTimerManager && g_pTimerManager->GetServerTime() < 2000) {
    g_pTimerManager->SetServerTime(2000);
  }
  const unsigned int live_time = g_pTimerManager ? g_pTimerManager->GetServerTime() : 2000;
  select_server->LastSendMsgTime = live_time > 1500 ? live_time - 1501 : 0;
  select_server->m_dwLastClickLoginBtnTime = 0;

  return select_server->OnControlEvent(B_LOGIN_OK, 0);
}

extern "C" int wyd_public_demo_unlock_select_character() {
  if (!g_pObjectManager) return 0;
  TMScene* scene = g_pObjectManager->GetCurrentScene();
  if (!scene || scene->GetSceneType() != ESCENE_TYPE::ESCENE_SELCHAR) return 0;

  auto* select_character = static_cast<TMSelectCharScene*>(scene);
  g_AccountLock = 1;
  if (select_character->m_pAccountLockDlg) {
    select_character->m_pAccountLockDlg->SetVisible(0);
  }
  if (select_character->m_pAccountLock) {
    select_character->m_pAccountLock->SetVisible(0);
  }
  if (select_character->m_pInputPWPanel) {
    select_character->m_pInputPWPanel->SetVisible(0);
  }
  return 1;
}

extern "C" int wyd_debug_selectchar_unlock(const char* numeric_token) {
  if (!g_pObjectManager || !numeric_token || !numeric_token[0]) return 0;
  TMScene* scene = g_pObjectManager->GetCurrentScene();
  if (!scene || scene->GetSceneType() != ESCENE_TYPE::ESCENE_SELCHAR) return 0;

  auto* select_character = static_cast<TMSelectCharScene*>(scene);
  if (g_AccountLock == 1) return 1;
  std::memset(select_character->keypass, 0, sizeof(select_character->keypass));
  std::snprintf(select_character->keypass, sizeof(select_character->keypass), "%s", numeric_token);
  g_AccountLock = 0;
  return select_character->OnControlEvent(66433, 0);
}

extern "C" int wyd_debug_selectchar_account_lock() {
  return g_AccountLock;
}

extern "C" int wyd_debug_selectchar_enter(int slot) {
  if (!g_pObjectManager || slot < 0 || slot >= 4) return 0;
  TMScene* scene = g_pObjectManager->GetCurrentScene();
  if (!scene || scene->GetSceneType() != ESCENE_TYPE::ESCENE_SELCHAR) return 0;

  auto* select_character = static_cast<TMSelectCharScene*>(scene);
  if (!select_character->m_pHuman[slot] ||
      g_pObjectManager->m_stSelCharData.MobName[slot][0] == 0) {
    return 0;
  }

  g_AccountLock = 1;
  if (select_character->m_pAccountLockDlg) {
    select_character->m_pAccountLockDlg->SetVisible(0);
  }
  if (select_character->m_pAccountLock) {
    select_character->m_pAccountLock->SetVisible(0);
  }
  if (select_character->m_pInputPWPanel) {
    select_character->m_pInputPWPanel->SetVisible(0);
  }
  g_pObjectManager->m_cCharacterSlot = static_cast<char>(slot);
  if (g_pTimerManager && g_pTimerManager->GetServerTime() < 2500) {
    g_pTimerManager->SetServerTime(2500);
  }
  select_character->m_dwLastClickLoginBtnTime = 0;
  return select_character->OnControlEvent(4612, 0);
}

extern "C" int wyd_send_skill_preset_sync(
    int action,
    int preset_index,
    const int16_t* slots,
    int slot_count,
    const char* preset_name) {
  if (action < 0 || action > 1 || preset_index < 0 ||
      preset_index >= static_cast<int>(wydm::kMaxSkillPresets)) {
    return 0;
  }
  return wydm::ProtocolClient::Instance().SendSkillPresetSync(
             static_cast<uint8_t>(action),
             static_cast<uint8_t>(preset_index),
             slots,
             slot_count,
             preset_name)
             ? 1
             : 0;
}

extern "C" int wyd_send_transcendence_cast(int skill_id, int target_id) {
  if (skill_id <= 0 || skill_id > 32767 || target_id <= 0 || target_id > 32767) {
    return 0;
  }
  return wydm::ProtocolClient::Instance().SendTranscendenceCast(
             static_cast<int16_t>(skill_id),
             static_cast<int16_t>(target_id))
             ? 1
             : 0;
}

extern "C" int wyd_send_equip_enhance_v2(
    int carry_slot,
    int use_protection,
    const char* idempotency_key) {
  if (carry_slot < 0 || carry_slot >= static_cast<int>(MAX_VISIBLE_CARRY)) {
    return 0;
  }
  return wydm::ProtocolClient::Instance().SendEquipEnhanceV2(
             static_cast<uint8_t>(carry_slot),
             use_protection != 0,
             idempotency_key)
             ? 1
             : 0;
}

extern "C" int wyd_send_equip_transfer(
    int source_carry_slot,
    int target_carry_slot,
    int material_carry_slot,
    const char* idempotency_key) {
  if (source_carry_slot < 0 || source_carry_slot >= static_cast<int>(MAX_VISIBLE_CARRY) ||
      target_carry_slot < 0 || target_carry_slot >= static_cast<int>(MAX_VISIBLE_CARRY) ||
      material_carry_slot < 0 || material_carry_slot >= static_cast<int>(MAX_VISIBLE_CARRY)) {
    return 0;
  }
  return wydm::ProtocolClient::Instance().SendEquipTransfer(
             static_cast<uint8_t>(source_carry_slot),
             static_cast<uint8_t>(target_carry_slot),
             static_cast<uint8_t>(material_carry_slot),
             idempotency_key)
             ? 1
             : 0;
}

extern "C" int wyd_send_season_progress_req() {
  return wydm::ProtocolClient::Instance().SendSeasonProgressReq() ? 1 : 0;
}

extern "C" int wyd_send_season_claim(unsigned int season_id, int tier, int premium_track) {
  if (tier < 0 || tier > 65535) {
    return 0;
  }
  return wydm::ProtocolClient::Instance().SendSeasonClaim(
             static_cast<uint32_t>(season_id),
             static_cast<uint16_t>(tier),
             premium_track != 0)
             ? 1
             : 0;
}

extern "C" const char* wyd_get_season_progress_json() {
  static char buffer[512];
  return wydm::ProtocolClient::Instance().FormatSeasonProgressJson(buffer, sizeof(buffer));
}

extern "C" int wyd_send_royal_arena_queue(int action) {
  if (action < 0 || action > 2) {
    return 0;
  }
  return wydm::ProtocolClient::Instance().SendRoyalArenaQueue(static_cast<uint8_t>(action))
             ? 1
             : 0;
}

extern "C" const char* wyd_get_royal_arena_json() {
  static char buffer[512];
  return wydm::ProtocolClient::Instance().FormatRoyalArenaJson(buffer, sizeof(buffer));
}

extern "C" int wyd_send_autohunt_config(int enabled,
                                        int hp_threshold_pct,
                                        int mp_threshold_pct,
                                        int search_radius,
                                        int attack_interval_ms,
                                        int potion_cooldown_ms,
                                        int auto_use_skill) {
  auto clamp_u8 = [](int v) -> uint8_t {
    if (v < 0) return 0u;
    if (v > 255) return 255u;
    return static_cast<uint8_t>(v);
  };
  auto clamp_u16 = [](int v) -> uint16_t {
    if (v < 0) return 0u;
    if (v > 65535) return 65535u;
    return static_cast<uint16_t>(v);
  };
  return wydm::ProtocolClient::Instance().SendAutoHuntConfig(
             enabled != 0,
             clamp_u8(hp_threshold_pct),
             clamp_u8(mp_threshold_pct),
             clamp_u8(search_radius),
             clamp_u16(attack_interval_ms),
             clamp_u16(potion_cooldown_ms),
             auto_use_skill != 0 ? 1u : 0u)
             ? 1
             : 0;
}

extern "C" const char* wyd_get_autohunt_json() {
  static char buffer[512];
  return wydm::ProtocolClient::Instance().FormatAutoHuntJson(buffer, sizeof(buffer));
}

extern "C" int wyd_debug_createchar_submit(const char* name) {
  if (!g_pObjectManager || !name || !name[0]) return 0;
  TMScene* scene = g_pObjectManager->GetCurrentScene();
  if (!scene || scene->GetSceneType() != ESCENE_TYPE::ESCENE_SELCHAR) return 0;
  auto* sel = static_cast<TMSelectCharScene*>(scene);
  if (!sel->m_pControlContainer) return 0;
  auto* edit = static_cast<SEditableText*>(sel->m_pControlContainer->FindControl(4626u));
  if (!edit) return 0;
  edit->SetText(const_cast<char*>(name));
  g_AccountLock = 1;
  sel->m_dwLastClickCreateBtnTime = 0;
  return sel->OnControlEvent(1545u, 0);
}

extern "C" int wyd_warrior_trigger_skill_vfx() {
  if (!g_pObjectManager) return 0;
  TMScene* scene = g_pObjectManager->GetCurrentScene();
  if (!scene) return 0;
  TMHuman* warrior = nullptr;
  if (scene->m_pMyHuman && scene->m_pMyHuman->m_bIsWarrior) {
    warrior = scene->m_pMyHuman;
  } else if (scene->GetSceneType() == ESCENE_TYPE::ESCENE_SELCHAR) {
    auto* sel = static_cast<TMSelectCharScene*>(scene);
    warrior = sel->m_pSampleHuman[4];
  }
  if (!warrior || !warrior->m_bIsWarrior) return 0;
  warrior->TriggerWarriorTranscendenceVfx();
  return 1;
}

extern "C" const char* wyd_warrior_asset_status_json() {
  static char buffer[768];
  TMHuman* warrior = nullptr;
  int scene_type = 0;

  if (g_pObjectManager) {
    TMScene* scene = g_pObjectManager->GetCurrentScene();
    if (scene) {
      scene_type = static_cast<int>(scene->GetSceneType());
      if (scene->m_pMyHuman && scene->m_pMyHuman->m_bIsWarrior) {
        warrior = scene->m_pMyHuman;
      } else if (scene->GetSceneType() == ESCENE_TYPE::ESCENE_SELCHAR) {
        auto* sel = static_cast<TMSelectCharScene*>(scene);
        for (int i = 0; i < 4 && !warrior; ++i) {
          if (sel->m_pHuman[i] && sel->m_pHuman[i]->m_bIsWarrior) {
            warrior = sel->m_pHuman[i];
          }
        }
        if (!warrior && sel->m_pSampleHuman[4]) {
          warrior = sel->m_pSampleHuman[4];
        }
      }
    }
  }

  const TMSkinMesh* skin = warrior ? warrior->m_pSkinMesh : nullptr;
  const int parts_loaded = skin ? skin->m_nWarriorPartsLoaded : 0;
  const int tex_bound = skin ? skin->m_nWarriorTexturesBound : 0;
  const bool mesh_loaded = skin != nullptr && skin->m_bWarriorMesh != 0 && parts_loaded >= 6;
  const bool using_tk_placeholder =
      !(warrior != nullptr && warrior->m_bIsWarrior && mesh_loaded) ||
      warrior->m_bUsingTkPlaceholder;
  const bool tex_loaded =
      skin != nullptr &&
      skin->m_bWarriorMesh != 0 &&
      tex_bound >= 6 &&
      g_pTextureManager != nullptr &&
      g_pTextureManager->GetModelTexture(TextureManager::kWarriorTexSlotArmor, 10000) != nullptr;
  const bool greatsword_loaded =
      g_pMeshManager != nullptr &&
      g_pMeshManager->GetCommonMesh(MeshManager::kWarriorGreatswordMeshSlot, 0, 10000) != nullptr;
  const bool slash_vfx_loaded =
      g_pTextureManager != nullptr &&
      g_pTextureManager->GetEffectTexture(TextureManager::kWarriorSlashVfxTexSlot, 10000) != nullptr;
  const int bone_ani_idx = skin ? skin->m_nBoneAniIndex : -1;
  const unsigned int bone_count =
      (bone_ani_idx >= 0 && bone_ani_idx < MAX_BONE_ANIMATION_LIST)
          ? MeshManager::m_BoneAnimationList[bone_ani_idx].numBone
          : 0u;
  const int ani_index = skin ? skin->m_nAniIndex : -1;
  const unsigned int ani_frame = skin ? skin->m_dwOffset : 0u;
  const unsigned int ani_ticks = skin ? skin->m_dwWarriorFrameTicks : 0u;
  const int active_class = (warrior && warrior->m_bIsWarrior) ? 45 : (warrior ? warrior->m_nClass : -1);
  const float scale = warrior ? warrior->m_fScale : 0.0f;
  const int right_hand_mesh = skin ? static_cast<int>(skin->m_Look.Mesh6) : -1;
  const int left_hand_mesh = skin ? static_cast<int>(skin->m_Look.Mesh7) : -1;
  const unsigned int vfx_triggers = warrior ? warrior->m_dwWarriorVfxTriggers : 0u;
  const bool swing_active =
      skin != nullptr &&
      skin->m_pSwingEffect[1] != nullptr &&
      skin->m_pSwingEffect[1]->m_dwStartTime != 0u &&
      skin->m_pSwingEffect[1]->m_dwSWTextureIndex == static_cast<unsigned int>(TextureManager::kWarriorSlashVfxTexSlot);
  const float sword_length = warrior ? warrior->m_fSowrdLength[1] : 0.0f;

  std::snprintf(
      buffer,
      sizeof(buffer),
      "{\"usingTkPlaceholder\":%s,\"warriorMeshLoaded\":%s,\"warriorTextureLoaded\":%s,"
      "\"warriorGreatswordLoaded\":%s,\"warriorSlashVfxLoaded\":%s,"
      "\"warriorPartMeshCount\":%d,\"warriorTextureBoundCount\":%d,"
      "\"rightHandMesh\":%d,\"leftHandMesh\":%d,"
      "\"warriorVfxTriggerCount\":%u,\"warriorSwingActive\":%s,\"warriorSwordLength\":%.2f,"
      "\"activeClass\":%d,\"animationIndex\":%d,\"animationFrame\":%u,"
      "\"animationTickCount\":%u,\"boneCount\":%u,\"scale\":%.2f,\"sceneType\":%d}",
      using_tk_placeholder ? "true" : "false",
      mesh_loaded ? "true" : "false",
      tex_loaded ? "true" : "false",
      greatsword_loaded ? "true" : "false",
      slash_vfx_loaded ? "true" : "false",
      parts_loaded,
      tex_bound,
      right_hand_mesh,
      left_hand_mesh,
      vfx_triggers,
      swing_active ? "true" : "false",
      sword_length,
      active_class,
      ani_index,
      ani_frame,
      ani_ticks,
      bone_count,
      scale,
      scene_type);
  return buffer;
}

extern "C" int wyd_start_client() {
  wchar_t empty_cmdline[] = L"";
  return wWinMain(reinterpret_cast<HINSTANCE>(1), nullptr, empty_cmdline, 1);
}

namespace {

void AppendJsonEscaped(std::string& out, const char* s) {
  out.push_back('"');
  if (s) {
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(s); *p; ++p) {
      const unsigned char c = *p;
      if (c == '"') {
        out.append("\\\"");
      } else if (c == '\\') {
        out.append("\\\\");
      } else if (c == '\b') {
        out.append("\\b");
      } else if (c == '\f') {
        out.append("\\f");
      } else if (c == '\n') {
        out.append("\\n");
      } else if (c == '\r') {
        out.append("\\r");
      } else if (c == '\t') {
        out.append("\\t");
      } else if (c < 0x20u) {
        char hex[8];
        std::snprintf(hex, sizeof(hex), "\\u%04x", static_cast<unsigned int>(c));
        out.append(hex);
      } else {
        out.push_back(static_cast<char>(c));
      }
    }
  }
  out.push_back('"');
}

const char* SceneTypeToName(ESCENE_TYPE t) {
  switch (t) {
    case ESCENE_TYPE::ESCENE_SELECT_SERVER:
    case ESCENE_TYPE::ESCENE_LOGIN:
      return "selectServer";
    case ESCENE_TYPE::ESCENE_SELCHAR:
      return "selectChar";
    case ESCENE_TYPE::ESCENE_FIELD:
      return "field";
    case ESCENE_TYPE::ESCENE_DEMO:
      return "demo";
    default:
      return "none";
  }
}

const char* ZoneNameForCoords(int x, int y) {
  const int village = BASE_GetVillage(x, y);
  switch (village) {
    case 0: return "Armia";
    case 1: return "Azran";
    case 2: return "Erion";
    case 3: return "Noatun";
    case 4: return "Nippleheim";
    default: return "Field";
  }
}

int CountCarryPotions(const STRUCT_MOB& mob, bool isMp) {
  int total = 0;
  for (int i = 0; i < 60; ++i) {
    const short idx = mob.Carry[i].sIndex;
    if (idx <= 0 || idx >= MAX_ITEMLIST) continue;
    const bool matchHp = (idx >= 400 && idx <= 405) || (idx >= 409 && idx <= 410) || (idx >= 682 && idx <= 685);
    const bool matchMp = (idx >= 406 && idx <= 408) || (idx >= 411 && idx <= 412) || (idx >= 686 && idx <= 689);
    if ((isMp && matchMp) || (!isMp && matchHp)) {
      int amt = BASE_GetItemAmount(const_cast<STRUCT_ITEM*>(&mob.Carry[i]));
      total += amt > 0 ? amt : 1;
    }
  }
  return total;
}

TMFieldScene* CurrentFieldScene() {
  if (!g_pObjectManager) return nullptr;
  TMScene* scene = g_pObjectManager->GetCurrentScene();
  if (!scene || scene->GetSceneType() != ESCENE_TYPE::ESCENE_FIELD) return nullptr;
  return static_cast<TMFieldScene*>(scene);
}

}  // namespace

extern "C" int wyd_set_ui_chrome_mode(int mode) {
  TMScene::SetUiChromeMode(mode);
  return TMScene::GetUiChromeMode();
}

extern "C" int wyd_get_ui_chrome_mode() {
  return TMScene::GetUiChromeMode();
}

extern "C" int wyd_set_power_save_fps(int fps) {
  TMScene::SetPowerSaveFps(fps);
  return TMScene::GetPowerSaveFps();
}

extern "C" const char* wyd_bridge_get_state_json() {
  static std::string out;
  out.clear();
  out.reserve(4096);

  TMScene* scene = g_pObjectManager ? g_pObjectManager->GetCurrentScene() : nullptr;
  const ESCENE_TYPE sceneType = scene ? scene->GetSceneType() : ESCENE_TYPE::ESCENE_NONE;
  const bool connected = (g_pSocketManager != nullptr && g_pSocketManager->Sock != 0);
  TMFieldScene* field = (sceneType == ESCENE_TYPE::ESCENE_FIELD) ? static_cast<TMFieldScene*>(scene) : nullptr;

  char numBuf[512];
  out.append("{\"version\":1,\"scene\":");
  AppendJsonEscaped(out, SceneTypeToName(sceneType));
  out.append(",\"sceneType\":");
  std::snprintf(numBuf, sizeof(numBuf), "%d", static_cast<int>(sceneType));
  out.append(numBuf);
  out.append(",\"chromeMode\":");
  std::snprintf(numBuf, sizeof(numBuf), "%d", TMScene::GetUiChromeMode());
  out.append(numBuf);
  out.append(",\"connected\":");
  out.append(connected ? "true" : "false");
  out.append(",\"needsPinUnlock\":");
  out.append((sceneType == ESCENE_TYPE::ESCENE_SELCHAR && g_AccountLock == 0) ? "true" : "false");

  out.append(",\"servers\":[");
  bool firstSrv = true;
  for (int g = 0; g < MAX_SERVERGROUP; ++g) {
    for (int s = 1; s < MAX_SERVERNUMBER; ++s) {
      if (g_pServerList[g][s][0] == '\0') continue;
      if (!firstSrv) out.push_back(',');
      firstSrv = false;
      std::snprintf(numBuf, sizeof(numBuf), "{\"group\":%d,\"index\":%d,\"host\":", g, s);
      out.append(numBuf);
      AppendJsonEscaped(out, g_pServerList[g][s]);
      out.push_back('}');
    }
  }
  out.push_back(']');

  out.append(",\"charSlots\":[");
  if (g_pObjectManager) {
    for (int i = 0; i < 4; ++i) {
      if (i > 0) out.push_back(',');
      const auto& sel = g_pObjectManager->m_stSelCharData;
      const bool occupied = sel.MobName[i][0] != '\0';
      std::snprintf(numBuf, sizeof(numBuf), "{\"slot\":%d,\"occupied\":%s,\"name\":", i, occupied ? "true" : "false");
      out.append(numBuf);
      AppendJsonEscaped(out, sel.MobName[i]);
      std::snprintf(
          numBuf,
          sizeof(numBuf),
          ",\"level\":%d,\"coin\":%d,\"exp\":%lld,\"face\":%d}",
          occupied ? static_cast<int>(sel.Score[i].Level) : 0,
          occupied ? sel.Coin[i] : 0,
          occupied ? sel.Exp[i] : 0LL,
          occupied ? static_cast<int>(sel.Equip[i][0].sIndex) : 0);
      out.append(numBuf);
    }
  }
  out.push_back(']');

  out.append(",\"player\":{");
  if (g_pObjectManager) {
    const auto& mob = g_pObjectManager->m_stMobData;
    const int px = (field && field->m_pMyHuman) ? static_cast<int>(field->m_pMyHuman->m_vecPosition.x) : static_cast<int>(mob.HomeTownX);
    const int py = (field && field->m_pMyHuman) ? static_cast<int>(field->m_pMyHuman->m_vecPosition.y) : static_cast<int>(mob.HomeTownY);
    const int hp = (field && field->m_pMyHuman) ? static_cast<int>(field->m_pMyHuman->m_stScore.Hp) : static_cast<int>(mob.CurrentScore.Hp);
    const int maxHp = (field && field->m_pMyHuman && field->m_pMyHuman->m_stScore.MaxHp > 0)
                          ? static_cast<int>(field->m_pMyHuman->m_stScore.MaxHp)
                          : static_cast<int>(mob.CurrentScore.MaxHp);
    const int mp = static_cast<int>(mob.CurrentScore.Mp);
    const int maxMp = static_cast<int>(mob.CurrentScore.MaxMp);
    const int classMaster = (field && field->m_pMyHuman) ? static_cast<int>(field->m_pMyHuman->Is2stClass()) : 2;
    out.append("\"name\":");
    AppendJsonEscaped(out, mob.MobName);
    std::snprintf(
        numBuf,
        sizeof(numBuf),
        ",\"level\":%d,\"classId\":%d,\"classMaster\":%d,\"hp\":%d,\"maxHp\":%d,\"mp\":%d,\"maxMp\":%d,\"exp\":%lld,\"gold\":%d,\"x\":%d,\"y\":%d,\"statPoints\":%d,\"skillPoints\":%d,\"zone\":",
        static_cast<int>(mob.CurrentScore.Level),
        static_cast<int>(static_cast<unsigned char>(mob.Class)),
        classMaster,
        hp,
        maxHp,
        mp,
        maxMp,
        mob.Exp,
        mob.Coin,
        px,
        py,
        static_cast<int>(mob.ScoreBonus),
        static_cast<int>(mob.SkillBonus));
    out.append(numBuf);
    AppendJsonEscaped(out, ZoneNameForCoords(px, py));

    out.append(",\"buffs\":[");
    bool firstBuff = true;
    if (field && field->m_pMyHuman) {
      for (int i = 0; i < 32; ++i) {
        const auto& aff = field->m_pMyHuman->m_stAffect[i];
        if (aff.Type <= 0) continue;
        if (!firstBuff) out.push_back(',');
        firstBuff = false;
        std::snprintf(numBuf, sizeof(numBuf), "{\"type\":%d,\"level\":%d,\"value\":%d,\"time\":%d}",
                      static_cast<int>(aff.Type), static_cast<int>(aff.Level), static_cast<int>(aff.Value), aff.Time);
        out.append(numBuf);
      }
    }
    out.push_back(']');
  } else {
    out.append("\"name\":\"\",\"level\":0,\"classId\":0,\"classMaster\":2,\"hp\":0,\"maxHp\":0,\"mp\":0,\"maxMp\":0,\"exp\":0,\"gold\":0,\"x\":0,\"y\":0,\"statPoints\":0,\"skillPoints\":0,\"zone\":\"Field\",\"buffs\":[]");
  }
  out.push_back('}');

  const auto& ah = wydm::ProtocolClient::Instance().LastAutoHuntConfig();
  std::snprintf(
      numBuf,
      sizeof(numBuf),
      ",\"autoHunt\":{\"enabled\":%s,\"hpPct\":%u,\"mpPct\":%u,\"radius\":%u,\"autoUseSkill\":%s}",
      ah.enabled ? "true" : "false",
      static_cast<unsigned int>(ah.hpThresholdPct),
      static_cast<unsigned int>(ah.mpThresholdPct),
      static_cast<unsigned int>(ah.searchRadius),
      ah.autoUseSkill ? "true" : "false");
  out.append(numBuf);
  std::snprintf(
      numBuf,
      sizeof(numBuf),
      ",\"autoMove\":{\"active\":%s,\"targetX\":%d,\"targetY\":%d}}",
      (field && field->m_bMobileAutoMove) ? "true" : "false",
      field ? field->m_nMobileAutoMoveTargetX : 0,
      field ? field->m_nMobileAutoMoveTargetY : 0);
  out.append(numBuf);
  return out.c_str();
}

extern "C" const char* wyd_bridge_get_combat_json() {
  static std::string out;
  out.clear();
  out.reserve(4096);

  TMFieldScene* field = CurrentFieldScene();
  char numBuf[384];
  out.append("{\"lockedTarget\":");
  if (field && field->m_pTargetHuman && field->m_pTargetHuman->m_stScore.Hp > 0) {
    TMHuman* t = field->m_pTargetHuman;
    out.append("{\"id\":");
    std::snprintf(numBuf, sizeof(numBuf), "%u", t->m_dwID);
    out.append(numBuf);
    out.append(",\"name\":");
    AppendJsonEscaped(out, t->m_szName);
    std::snprintf(
        numBuf,
        sizeof(numBuf),
        ",\"hp\":%d,\"maxHp\":%d,\"level\":%d,\"x\":%d,\"y\":%d,\"isNpc\":%s}",
        static_cast<int>(t->m_stScore.Hp),
        static_cast<int>(t->m_stScore.MaxHp),
        static_cast<int>(t->m_stScore.Level),
        static_cast<int>(t->m_vecPosition.x),
        static_cast<int>(t->m_vecPosition.y),
        t->IsMerchant() ? "true" : "false");
    out.append(numBuf);
  } else {
    out.append("null");
  }

  out.append(",\"nearbyEntities\":[");
  if (field && field->m_pMyHuman && field->m_pHumanContainer) {
    auto* node = static_cast<TMHuman*>(field->m_pHumanContainer->m_pDown);
    int count = 0;
    int guard = 0;
    while (node && guard < 1000 && count < 24) {
      ++guard;
      if (node != field->m_pMyHuman && node->m_stScore.Hp > 0) {
        const float dx = node->m_vecPosition.x - field->m_pMyHuman->m_vecPosition.x;
        const float dy = node->m_vecPosition.y - field->m_pMyHuman->m_vecPosition.y;
        const float dist = sqrtf(dx * dx + dy * dy);
        if (dist <= 24.0f) {
          if (count > 0) out.push_back(',');
          std::snprintf(numBuf, sizeof(numBuf), "{\"id\":%u,\"name\":", node->m_dwID);
          out.append(numBuf);
          AppendJsonEscaped(out, node->m_szName);
          std::snprintf(
              numBuf,
              sizeof(numBuf),
              ",\"hp\":%d,\"maxHp\":%d,\"x\":%d,\"y\":%d,\"dist\":%.1f,\"isNpc\":%s,\"isHostile\":%s}",
              static_cast<int>(node->m_stScore.Hp),
              static_cast<int>(node->m_stScore.MaxHp),
              static_cast<int>(node->m_vecPosition.x),
              static_cast<int>(node->m_vecPosition.y),
              dist,
              node->IsMerchant() ? "true" : "false",
              (node->m_dwID >= 1000 && !node->IsMerchant()) ? "true" : "false");
          out.append(numBuf);
          ++count;
        }
      }
      node = static_cast<TMHuman*>(node->m_pNextLink);
    }
  }
  out.push_back(']');

  const auto& preset = wydm::ProtocolClient::Instance().LastSkillPreset();
  std::snprintf(numBuf, sizeof(numBuf), ",\"activePreset\":%u,\"skillSlots\":[", static_cast<unsigned int>(preset.presetIndex));
  out.append(numBuf);
  const unsigned int nowMs = g_pTimerManager ? g_pTimerManager->GetServerTime() : 0;
  const int mobClass = g_pObjectManager ? static_cast<unsigned char>(g_pObjectManager->m_stMobData.Class) : 0;
  for (int i = 0; i < 6; ++i) {
    if (i > 0) out.push_back(',');
    const unsigned char raw = g_pObjectManager ? static_cast<unsigned char>(g_pObjectManager->m_cShortSkill[i]) : 0xFFu;
    const int resolved = (raw == 0xFFu) ? -1 : ClientResolveHotbarSkillIndex(mobClass, raw);
    unsigned int remainMs = 0;
    unsigned int totalMs = 0;
    if (field && resolved >= 0 && resolved < MAX_SPELL_LIST) {
      int delay = g_pSpell[resolved].Delay;
      if (delay < 1) delay = 1;
      totalMs = static_cast<unsigned int>(delay) * 1000u;
      const unsigned int elapsed = nowMs - field->m_dwSkillLastTime[resolved];
      if (field->m_dwSkillLastTime[resolved] != 0 && elapsed < totalMs) {
        remainMs = totalMs - elapsed;
      }
    }
    std::snprintf(
        numBuf,
        sizeof(numBuf),
        "{\"slot\":%d,\"skillId\":%d,\"cooldownMs\":%u,\"cooldownTotalMs\":%u,\"mana\":%d}",
        i,
        resolved,
        remainMs,
        totalMs,
        (resolved >= 0 && resolved < MAX_SPELL_LIST) ? g_pSpell[resolved].ManaSpent : 0);
    out.append(numBuf);
  }
  out.push_back(']');

  const auto& tr = wydm::ProtocolClient::Instance().LastTranscendenceCast();
  const int hpPots = g_pObjectManager ? CountCarryPotions(g_pObjectManager->m_stMobData, false) : 0;
  const int mpPots = g_pObjectManager ? CountCarryPotions(g_pObjectManager->m_stMobData, true) : 0;
  std::snprintf(
      numBuf,
      sizeof(numBuf),
      ",\"transcendence\":{\"skillId\":%d,\"nextReadySec\":%u},\"hpPotionCount\":%d,\"mpPotionCount\":%d}",
      static_cast<int>(tr.skillId),
      tr.nextReadySec,
      hpPots,
      mpPots);
  out.append(numBuf);
  return out.c_str();
}

extern "C" const char* wyd_bridge_get_inventory_json() {
  static std::string out;
  out.clear();
  out.reserve(8192);

  auto appendItem = [&](int slot, const STRUCT_ITEM& item) {
    char numBuf[128];
    const bool valid = item.sIndex > 0 && item.sIndex < MAX_ITEMLIST;
    std::snprintf(numBuf, sizeof(numBuf), "{\"slot\":%d,\"id\":%d,\"name\":", slot, static_cast<int>(item.sIndex));
    out.append(numBuf);
    AppendJsonEscaped(out, valid ? g_pItemList[item.sIndex].Name : "");
    const int amount = valid ? BASE_GetItemAmount(const_cast<STRUCT_ITEM*>(&item)) : 0;
    const int refine = valid ? BASE_GetItemSanc(const_cast<STRUCT_ITEM*>(&item)) : 0;
    std::snprintf(
        numBuf,
        sizeof(numBuf),
        ",\"amount\":%d,\"refine\":%d,\"price\":%d,\"pos\":%d}",
        amount > 0 ? amount : (valid ? 1 : 0),
        refine,
        valid ? g_pItemList[item.sIndex].nPrice : 0,
        valid ? g_pItemList[item.sIndex].nPos : 0);
    out.append(numBuf);
  };

  out.append("{\"equip\":[");
  if (g_pObjectManager) {
    for (int i = 0; i < 18; ++i) {
      if (i > 0) out.push_back(',');
      appendItem(i, g_pObjectManager->m_stMobData.Equip[i]);
    }
  }
  out.append("],\"carry\":[");
  if (g_pObjectManager) {
    for (int i = 0; i < 60; ++i) {
      if (i > 0) out.push_back(',');
      appendItem(i, g_pObjectManager->m_stMobData.Carry[i]);
    }
  }
  out.append("]}");
  return out.c_str();
}

extern "C" const char* wyd_bridge_get_skills_json() {
  static std::string out;
  out.clear();
  out.reserve(4096);

  char numBuf[384];
  if (!g_pObjectManager) {
    out.assign("{\"classId\":0,\"skillPoints\":0,\"learnedMaskLo\":0,\"learnedMaskHi\":0,\"masteries\":[0,0,0],\"skills\":[]}");
    return out.c_str();
  }

  const auto& mob = g_pObjectManager->m_stMobData;
  const int cls = static_cast<unsigned char>(mob.Class);
  const int baseStart = ClientClassBaseSkillStart(cls);
  std::snprintf(
      numBuf,
      sizeof(numBuf),
      "{\"classId\":%d,\"skillPoints\":%d,\"learnedMaskLo\":%u,\"learnedMaskHi\":%u,\"masteries\":[%d,%d,%d],\"skills\":[",
      cls,
      static_cast<int>(mob.SkillBonus),
      mob.LearnedSkill[0],
      mob.LearnedSkill[1],
      static_cast<int>(mob.CurrentScore.Special[1]),
      static_cast<int>(mob.CurrentScore.Special[2]),
      static_cast<int>(mob.CurrentScore.Special[3]));
  out.append(numBuf);

  for (int i = 0; i < 24; ++i) {
    if (i > 0) out.push_back(',');
    const int skillId = baseStart + i;
    const bool learned = (mob.LearnedSkill[0] & (1u << i)) != 0;
    const int itemIdx = ClientSkillIndexToItemIndex(cls, skillId);
    const char* name = (itemIdx >= 0 && itemIdx < MAX_ITEMLIST) ? g_pItemList[itemIdx].Name : "";
    std::snprintf(numBuf, sizeof(numBuf), "{\"index\":%d,\"skillId\":%d,\"learned\":%s,\"mana\":%d,\"delay\":%d,\"name\":",
                  i,
                  skillId,
                  learned ? "true" : "false",
                  (skillId >= 0 && skillId < MAX_SPELL_LIST) ? g_pSpell[skillId].ManaSpent : 0,
                  (skillId >= 0 && skillId < MAX_SPELL_LIST) ? g_pSpell[skillId].Delay : 0);
    out.append(numBuf);
    AppendJsonEscaped(out, name);
    out.push_back('}');
  }
  out.append("]}");
  return out.c_str();
}

extern "C" const char* wyd_bridge_get_npc_dialog_json() {
  static std::string out;
  out.clear();
  out.reserve(4096);

  TMFieldScene* field = CurrentFieldScene();
  if (!field || !field->m_bMobileShopOpen) {
    out.assign("{\"open\":false,\"npcId\":0,\"npcName\":\"\",\"dialogText\":\"\",\"shopType\":0,\"items\":[]}");
    return out.c_str();
  }

  TMHuman* npc = (g_pObjectManager && field->m_dwMobileShopNpcId)
                     ? g_pObjectManager->GetHumanByID(field->m_dwMobileShopNpcId)
                     : nullptr;
  char numBuf[128];
  std::snprintf(numBuf, sizeof(numBuf), "{\"open\":true,\"npcId\":%u,\"npcName\":", field->m_dwMobileShopNpcId);
  out.append(numBuf);
  AppendJsonEscaped(out, npc ? npc->m_szName : "");
  out.append(",\"dialogText\":\"\",\"shopType\":");
  std::snprintf(numBuf, sizeof(numBuf), "%d,\"items\":[", field->m_nMobileShopType);
  out.append(numBuf);
  bool first = true;
  for (int i = 0; i < field->m_nMobileShopItemCount && i < 39; ++i) {
    const STRUCT_ITEM& it = field->m_stMobileShopItems[i];
    if (it.sIndex <= 0 || it.sIndex >= MAX_ITEMLIST) continue;
    if (!first) out.push_back(',');
    first = false;
    std::snprintf(numBuf, sizeof(numBuf), "{\"slot\":%d,\"id\":%d,\"price\":%d,\"name\":",
                  i, static_cast<int>(it.sIndex), g_pItemList[it.sIndex].nPrice);
    out.append(numBuf);
    AppendJsonEscaped(out, g_pItemList[it.sIndex].Name);
    out.push_back('}');
  }
  out.append("]}");
  return out.c_str();
}

extern "C" const char* wyd_bridge_get_chat_json(unsigned int sinceSeq) {
  static std::string out;
  out.clear();
  out.reserve(4096);

  TMFieldScene* field = CurrentFieldScene();
  if (!field || !field->m_pChatList) {
    out.assign("{\"lastSeq\":0,\"messages\":[]}");
    return out.c_str();
  }

  const int total = field->m_pChatList->m_nNumItem;
  const unsigned int lastSeq = total > 0 ? static_cast<unsigned int>(total) : 0u;
  int start = static_cast<int>(sinceSeq);
  if (start < 0) start = 0;
  if (total - start > 30) start = total - 30;
  if (start < 0) start = 0;

  char numBuf[64];
  std::snprintf(numBuf, sizeof(numBuf), "{\"lastSeq\":%u,\"messages\":[", lastSeq);
  out.append(numBuf);
  bool first = true;
  for (int i = start; i < total; ++i) {
    SListBoxItem* item = field->m_pChatList->m_pItemList[i];
    if (!item) continue;
    const char* text = item->GetText();
    if (!text || !text[0]) continue;
    if (!first) out.push_back(',');
    first = false;
    std::snprintf(numBuf, sizeof(numBuf), "{\"seq\":%d,\"text\":", i + 1);
    out.append(numBuf);
    AppendJsonEscaped(out, text);
    out.push_back('}');
  }
  out.append("]}");
  return out.c_str();
}

extern "C" int wyd_mobile_set_move_vector(float dx, float dy) {
  TMFieldScene* field = CurrentFieldScene();
  return field ? field->SetMobileMoveVector(dx, dy) : 0;
}

extern "C" int wyd_mobile_move_to(int x, int y) {
  TMFieldScene* field = CurrentFieldScene();
  return field ? field->StartMobileAutoMove(x, y) : 0;
}

extern "C" int wyd_mobile_stop_auto_move() {
  TMFieldScene* field = CurrentFieldScene();
  if (!field) return 0;
  field->StopMobileAutoMove();
  return 1;
}

extern "C" int wyd_mobile_lock_target(int entityIdOrNearest, int cycleNext) {
  TMFieldScene* field = CurrentFieldScene();
  return field ? field->MobileLockTarget(entityIdOrNearest, cycleNext) : 0;
}

extern "C" int wyd_mobile_basic_attack() {
  TMFieldScene* field = CurrentFieldScene();
  return field ? field->MobileBasicAttack() : 0;
}

extern "C" int wyd_mobile_cast_skill(int slotIndex) {
  TMFieldScene* field = CurrentFieldScene();
  return field ? field->MobileCastSkill(slotIndex) : 0;
}

extern "C" int wyd_mobile_cast_transcendence() {
  TMFieldScene* field = CurrentFieldScene();
  if (!field || !g_pObjectManager) return 0;
  const int cls = static_cast<unsigned char>(g_pObjectManager->m_stMobData.Class);
  const int skillId = (cls == 4) ? 143 : (ClientClassBaseSkillStart(cls) + 23);
  int targetId = field->m_pTargetHuman ? static_cast<int>(field->m_pTargetHuman->m_dwID) : 0;
  if (targetId <= 0) {
    targetId = field->MobileLockTarget(0, 0);
  }
  if (targetId <= 0 && field->m_pMyHuman) {
    targetId = static_cast<int>(field->m_pMyHuman->m_dwID);
  }
  return wyd_send_transcendence_cast(skillId, targetId);
}

extern "C" int wyd_mobile_use_potion(int kind) {
  TMFieldScene* field = CurrentFieldScene();
  if (!field) return 0;
  return (kind == 1) ? static_cast<int>(field->UseMPotion()) : static_cast<int>(field->UseHPotion());
}

extern "C" int wyd_mobile_interact_npc(int npcId) {
  TMFieldScene* field = CurrentFieldScene();
  return field ? field->MobileInteractNpc(npcId) : 0;
}

extern "C" int wyd_mobile_shop_buy(int shopSlot) {
  TMFieldScene* field = CurrentFieldScene();
  return field ? field->MobileShopBuy(shopSlot) : 0;
}

extern "C" int wyd_mobile_shop_close() {
  TMFieldScene* field = CurrentFieldScene();
  return field ? field->MobileShopClose() : 0;
}

extern "C" int wyd_mobile_inventory_action(int action, int slot, int targetSlot) {
  TMFieldScene* field = CurrentFieldScene();
  return field ? field->MobileInventoryAction(action, slot, targetSlot) : 0;
}

extern "C" int wyd_mobile_send_chat(int channel, const char* utf8Text) {
  TMFieldScene* field = CurrentFieldScene();
  return field ? field->MobileSendChat(channel, utf8Text) : 0;
}

extern "C" int wyd_mobile_login(const char* account, const char* password, int serverGroup, int serverIndex) {
  if (!g_pObjectManager || !g_pApp || !account || !password) return 0;
  const char* host = nullptr;
  if (serverGroup >= 0 && serverGroup < MAX_SERVERGROUP && serverIndex >= 1 && serverIndex < MAX_SERVERNUMBER &&
      g_pServerList[serverGroup][serverIndex][0] != '\0') {
    g_pObjectManager->m_nServerGroupIndex = serverGroup;
    g_pObjectManager->m_nServerIndex = serverIndex;
    host = g_pServerList[serverGroup][serverIndex];
  } else if (g_pServerList[0][1][0] != '\0') {
    g_pObjectManager->m_nServerGroupIndex = 0;
    g_pObjectManager->m_nServerIndex = 1;
    host = g_pServerList[0][1];
  }
  return wyd_debug_selectserver_login(account, password, host);
}

extern "C" int wyd_mobile_select_char(int slot) {
  return wyd_debug_selectchar_enter(slot);
}

extern "C" int wyd_mobile_create_char(int slot, const char* utf8Name, int classId) {
  (void)slot;
  if (!g_pObjectManager || !utf8Name || !utf8Name[0]) return 0;
  TMScene* scene = g_pObjectManager->GetCurrentScene();
  if (!scene || scene->GetSceneType() != ESCENE_TYPE::ESCENE_SELCHAR) return 0;
  auto* sel = static_cast<TMSelectCharScene*>(scene);
  if (classId >= 0 && classId < TMSelectCharScene::kCreateClassCount) {
    sel->SelectCreateClass(classId);
  }
  return wyd_debug_createchar_submit(utf8Name);
}

extern "C" int wyd_mobile_submit_pin(const char* pin6) {
  return wyd_debug_selectchar_unlock(pin6);
}

extern "C" const char* wyd_bridge_get_quests_json() {
  static std::string out;
  out.clear();
  out.reserve(512);

  const auto& q = wydm::ProtocolClient::Instance().LastQuestProgress();
  char numBuf[384];
  if (q.rxCount == 0u || q.questId == 0u) {
    std::snprintf(numBuf, sizeof(numBuf), "{\"active\":null,\"completedCount\":%u}",
                  static_cast<unsigned int>(q.completedCount));
    out.assign(numBuf);
    return out.c_str();
  }

  out.append("{\"active\":{");
  std::snprintf(
      numBuf, sizeof(numBuf),
      "\"questId\":%u,\"status\":%u,\"progress\":%u,\"targetCount\":%u,"
      "\"targetX\":%u,\"targetY\":%u,\"objectiveType\":%u,\"warpAllowed\":%s,"
      "\"rewardExp\":%u,\"rewardGold\":%u,\"title\":",
      static_cast<unsigned int>(q.questId),
      static_cast<unsigned int>(q.status),
      static_cast<unsigned int>(q.progress),
      static_cast<unsigned int>(q.targetCount),
      static_cast<unsigned int>(q.targetX),
      static_cast<unsigned int>(q.targetY),
      static_cast<unsigned int>(q.objectiveType),
      q.warpAllowed != 0u ? "true" : "false",
      static_cast<unsigned int>(q.rewardExp),
      static_cast<unsigned int>(q.rewardGold));
  out.append(numBuf);
  AppendJsonEscaped(out, q.titleUtf8);
  std::snprintf(numBuf, sizeof(numBuf), "},\"completedCount\":%u}",
                static_cast<unsigned int>(q.completedCount));
  out.append(numBuf);
  return out.c_str();
}

extern "C" int wyd_mobile_quest_action(int action, int questId, int param) {
  if (action < 0 || action > 4 || questId < 0 || param < 0) return 0;
  return wydm::ProtocolClient::Instance().SendQuestAction(
             static_cast<uint8_t>(action),
             static_cast<uint16_t>(questId),
             static_cast<uint16_t>(param))
             ? 1
             : 0;
}

extern "C" const char* wyd_bridge_get_mail_json() {
  static std::string out;
  out.clear();
  out.reserve(2048);

  const auto& mb = wydm::ProtocolClient::Instance().MailBox();
  char buf[256];
  std::snprintf(
      buf, sizeof(buf),
      "{\"unreadCount\":%u,\"lastStatus\":%u,\"mails\":[",
      static_cast<unsigned int>(mb.unreadCount),
      static_cast<unsigned int>(mb.lastStatus));
  out.append(buf);

  for (size_t i = 0; i < mb.count && i < wydm::kMaxCachedMails; ++i) {
    const auto& m = mb.mails[i];
    if (i > 0) out.push_back(',');
    std::snprintf(
        buf, sizeof(buf),
        "{\"mailId\":%u,\"read\":%s,\"claimed\":%s,\"hasAttachment\":%s,"
        "\"rewardExp\":%u,\"rewardGold\":%u,\"rewardItemId\":%u,\"rewardItemQty\":%u,\"title\":",
        static_cast<unsigned int>(m.mailId),
        m.read ? "true" : "false",
        m.claimed ? "true" : "false",
        m.hasAttachment ? "true" : "false",
        static_cast<unsigned int>(m.rewardExp),
        static_cast<unsigned int>(m.rewardGold),
        static_cast<unsigned int>(m.rewardItemId),
        static_cast<unsigned int>(m.rewardItemQty));
    out.append(buf);
    AppendJsonEscaped(out, m.titleUtf8);
    out.append(",\"body\":");
    AppendJsonEscaped(out, m.bodyUtf8);
    out.push_back('}');
  }

  out.append("]}");
  return out.c_str();
}

extern "C" int wyd_mobile_mail_action(int action, int mailId) {
  if (action < 0 || action > 3 || mailId < 0) return 0;
  return wydm::ProtocolClient::Instance().SendMailAction(
             static_cast<uint8_t>(action),
             static_cast<uint32_t>(mailId))
             ? 1
             : 0;
}
