#pragma once
// ══════════════════════════════════════════════════════════════════════════════
//  Engine.h — Umbrella header
//
//  3. şahıs kullanıcı tek satırla tüm motora erişir:
//      #include <Engine.h>
//
//  (Tek tek alt başlıkları include etmesi gerekmez.)
// ══════════════════════════════════════════════════════════════════════════════

// ── Core ────────────────────────────────────────────────────────────────────
#include "Core/Types.h"
#include "Core/Log.h"
#include "Core/AppConfig.h"
#include "Core/Window.h"
#include "Core/Input.h"
#include "Core/InputMap.h"
#include "Core/Tween.h"
#include "Core/MathUtils.h"
#include "Core/Random.h"
#include "Core/Signal.h"

// ── Application ───────────────────────────────────────────────────────────────
#include "Application.h"

// ── ECS ───────────────────────────────────────────────────────────────────────
#include "ECS/Components.h"
#include "ECS/ScriptRegistry.h"
#include "ECS/Script.h"        // oyun davranışı yazmanın kısa yolu

// ── Renderer ──────────────────────────────────────────────────────────────────
#include "Renderer/Renderer2D.h"
#include "Renderer/Font.h"
#include "Renderer/DebugDraw.h"

// ── Systems (v3) ──────────────────────────────────────────────────────────────
#include "Systems/ParticleSystem.h"
#include "Renderer/TilemapRenderer.h"
#include "Assets/TiledImporter.h"

// ── Physics ───────────────────────────────────────────────────────────────────
#include "Physics/PhysicsWorld.h"
#include "Physics/PhysicsHelpers.h"
#include "Physics/PhysicsQuery.h"

// ── Audio ─────────────────────────────────────────────────────────────────────
#include "Audio/AudioEngine.h"

// ── Assets ────────────────────────────────────────────────────────────────────
#include "Assets/AssetManager.h"

// ── Scene ─────────────────────────────────────────────────────────────────────
#include "Scene/Scene.h"          // Entity de burada (ileride ECS/Entity.h'a taşınabilir)
#include "Scene/SceneManager.h"
#include "Scene/SceneSerializer.h"
#include "Scene/EventBus.h"
#include "Scene/Timers.h"
#include "Scene/TweenManager.h"

// ── Renderer araçları ─────────────────────────────────────────────────────────
#include "Renderer/ScreenCapture.h"
