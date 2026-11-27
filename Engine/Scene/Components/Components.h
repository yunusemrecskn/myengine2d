#pragma once
// ══════════════════════════════════════════════════════════════════════════════
//  Bütün bileşenler. Her alan kendi başlığındadır (B5b); bu dosya toplayıcıdır,
//  script'ler ve sistemler bunu (ya da <Engine.h>'ı) include eder.
// ══════════════════════════════════════════════════════════════════════════════
#include <entt/entt.hpp>

#include "Scene/Components/CoreComponents.h"
#include "Scene/Components/RenderComponents.h"
#include "Scene/Components/PhysicsComponents.h"
#include "Scene/Components/NavigationComponents.h"
#include "Scene/Components/AudioComponents.h"
#include "Scene/Components/SpriteAnimationComponent.h"
#include "Scene/Components/ScriptComponents.h"
#include "Scene/Components/TilemapComponents.h"
#include "Scene/Components/ParticleComponents.h"

// Arayüz bileşenleri (UIRect, UIButton, UILabel...)
#include "Scene/Components/UIComponents.h"

// Anahtar kareli animasyon (AnimationPlayer)
#include "Scene/Components/AnimationComponents.h"
#include "Scene/Components/AnimationTreeComponent.h"

// GPU parçacıkları (GPUParticles2D)
#include "Scene/Components/GPUParticlesComponent.h"
#include "Scene/Components/PathComponents.h"
#include "Scene/Components/IKComponents.h"
#include "Scene/Components/SaveComponents.h"
