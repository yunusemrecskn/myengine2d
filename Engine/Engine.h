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
#include "Platform/AppConfig.h"
#include "Platform/Window.h"
#include "Platform/Input.h"
#include "Platform/InputMap.h"
#include "Core/Tween.h"
#include "Core/MathUtils.h"
#include "Core/Random.h"
#include "Core/Signal.h"

// ── Application ───────────────────────────────────────────────────────────────
#include "Runtime/Application.h"

// ── ECS ───────────────────────────────────────────────────────────────────────
#include "Scene/Components/Components.h"
#include "Gameplay/ScriptRegistry.h"
#include "Gameplay/Script.h"        // oyun davranışı yazmanın kısa yolu

// ── Renderer ──────────────────────────────────────────────────────────────────
#include "Renderer/Renderer2D.h"
#include "Renderer/Font.h"
#include "SceneRender/DebugDraw.h"

// ── Systems (v3) ──────────────────────────────────────────────────────────────
#include "Systems/ParticleSystem.h"
#include "SceneRender/TilemapRenderer.h"
#include "Scene/Autotile.h"         // terrain ile karo boyama
#include "Scene/Import/TiledImporter.h"

// ── Physics ───────────────────────────────────────────────────────────────────
#include "Physics/PhysicsWorld.h"
#include "Physics/PhysicsHelpers.h"
#include "Physics/PhysicsQuery.h"

// ── Audio ─────────────────────────────────────────────────────────────────────
#include "Audio/AudioEngine.h"

// ── Assets ────────────────────────────────────────────────────────────────────
#include "Assets/AssetManager.h"

// ── Scene ─────────────────────────────────────────────────────────────────────
#include "Scene/Scene.h"          // Entity de burada (ileride Scene/Entity.h'a taşınabilir)
#include "Runtime/SceneManager.h"
#include "Scene/SceneSerializer.h"
#include "Scene/EventBus.h"
#include "Scene/Timers.h"
#include "Scene/TweenManager.h"

// ── Renderer araçları ─────────────────────────────────────────────────────────
#include "Renderer/ScreenCapture.h"
