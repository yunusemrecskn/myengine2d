#pragma once
#include <entt/entt.hpp>

class Scene;

// ══════════════════════════════════════════════════════════════════════════════
//  CharacterBody — Godot CharacterBody2D::move_and_slide karşılığı
//
//  CharacterBodyComponent::velocity ile karakteri bir karelik hareket ettirir:
//  önündeki engele kadar süpürür (Box2D şekil süpürmesi), temas yüzeylerini
//  toplayıp kalan hareketi onlar boyunca kaydırır (Box2D yüzey çözücüsü),
//  sonra zemin/duvar/tavan durumunu ve hızı günceller. Karakterin kendi
//  şekli, tetik alanları ve alttan gelinen tek yönlü platformlar atlanır.
//
//  Script'ten Script::moveAndSlide(dt) ile çağrılır.
// ══════════════════════════════════════════════════════════════════════════════
namespace Physics {

// Bir şeye çarptıysa true. Sahnede fizik yoksa ya da nesnenin çarpıştırıcısı
// yoksa karakter yalnız hızıyla taşınır (çarpışmasız).
bool moveAndSlide(Scene& scene, entt::entity entity, float dt);

} // namespace Physics
