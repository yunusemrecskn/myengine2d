#pragma once
// Animasyon durum makinesi bileşeni. Toplayıcı: Scene/Components/Components.h
#include <glm/glm.hpp>
#include <cstdint>
#include <string>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  AnimationTree — animasyon durum makinesi (C3.2; Godot AnimationTree +
//  AnimationNodeStateMachine karşılığı)
//
//  Durumlar aynı nesnedeki animasyonları oynatır: önce AnimationPlayer'da o
//  adda animasyon aranır, yoksa SpriteAnimation'da o adda klip. Script'ler
//  yalnız parametreleri yazar ("hiz", "yerde", "saldir"); hangi animasyonun
//  çalacağına geçişler karar verir:
//      Bekle ──hiz > 10──▶ Kos ──yerde = hayır──▶ Zipla ──(bitince)──▶ Bekle
//
//  Geçiş: kaynak durum (ya da "herhangi bir durum"), hedef, hepsi sağlanması
//  gereken koşullar, "animasyon bitince" bekleme ve çapraz geçiş süresi
//  (AnimationPlayer'da iki animasyon karışır; sprite klipleri hemen geçer).
//  Geçişler listedeki sırayla denenir; karede en çok bir geçiş olur.
//
//  1D karışım: durum bir parametreye göre noktalar arasında karışır (ör. hız
//  0 → "bekle", 120 → "yuru", 300 → "kos"). AnimationPlayer animasyonları iki
//  komşu nokta arasında ağırlıkla karışır; sprite kliplerinde en yakın nokta.
//
//  Parametre türleri: Açık/kapalı, Sayı, Tetik (bir geçiş kullanınca kendiliğinden
//  kapanır: "saldir", "hasar_aldi").
//
//  Sahne dosyasında geçişler durum adlarıyla yazılır ("*" = herhangi biri).
// ══════════════════════════════════════════════════════════════════════════════

enum class AnimParamType : std::uint8_t { Bool, Float, Trigger };

struct AnimParam {
    std::string   name;
    AnimParamType type = AnimParamType::Bool;
    float         value = 0.f;    // varsayılan (Bool/Tetik: 0 ya da 1)
};

enum class AnimCompare : std::uint8_t { IsTrue, IsFalse, Greater, Less, Equal, NotEqual };

struct AnimCondition {
    std::string param;
    AnimCompare op = AnimCompare::IsTrue;
    float       value = 0.f;      // Greater/Less/Equal/NotEqual karşılaştırma değeri
};

struct AnimTransition {
    int   from = -1;              // durum sırası; -1 = herhangi bir durumdan
    int   to = 0;
    std::vector<AnimCondition> conditions;   // hepsi sağlanmalı (boş: koşulsuz)
    bool  atEnd = false;          // kaynak animasyon bitince (döngülüde bir tur sonra)
    float fade = 0.15f;           // çapraz geçiş süresi (saniye)
};

struct AnimBlendPoint {
    float       at = 0.f;
    std::string animation;
};

struct AnimState {
    std::string name = "Durum";
    std::string animation;        // AnimationPlayer animasyonu ya da sprite klibi
    float       speed = 1.f;
    std::string blendParam;       // boş değilse 1D karışım (points kullanılır)
    std::vector<AnimBlendPoint> points;   // at'e göre sıralı
    glm::vec2   position{ 0.f };  // grafikteki yeri (editör)
};

// Dosyadaki adlar: koşul "true", "false", ">", "<", "==", "!="; tür "bool", "float", "trigger".
inline const char* animCompareName(AnimCompare op) {
    static const char* const names[] = { "true", "false", ">", "<", "==", "!=" };
    const int i = static_cast<int>(op);
    return i >= 0 && i < 6 ? names[i] : names[0];
}
inline bool animCompareFromName(const std::string& name, AnimCompare& out) {
    for (int i = 0; i < 6; ++i)
        if (name == animCompareName(static_cast<AnimCompare>(i))) { out = static_cast<AnimCompare>(i); return true; }
    return false;
}
inline const char* animParamTypeName(AnimParamType type) {
    static const char* const names[] = { "bool", "float", "trigger" };
    const int i = static_cast<int>(type);
    return i >= 0 && i < 3 ? names[i] : names[0];
}
inline bool animParamTypeFromName(const std::string& name, AnimParamType& out) {
    for (int i = 0; i < 3; ++i)
        if (name == animParamTypeName(static_cast<AnimParamType>(i))) { out = static_cast<AnimParamType>(i); return true; }
    return false;
}

struct AnimationTreeComponent {
    std::vector<AnimParam>      params;
    std::vector<AnimState>      states;
    std::vector<AnimTransition> transitions;
    std::string start;            // başlangıç durumu (boşsa ilk durum)
    bool        active = true;

    // Çalışma zamanı (kaydedilmez)
    std::vector<float> values;    // parametrelerin güncel değerleri (params sırasıyla)
    int   current = -1;           // states içindeki sıra
    int   previous = -1;
    float stateTime = 0.f;        // durumda geçen animasyon süresi
    float fadeTime = 0.f, fadeLength = 0.f;
    std::string playing;          // durumun şu an oynattığı animasyon (karışımda değişir)
    std::string fadingFrom;       // çapraz geçişte çıkılan animasyon
    float fadingFromTime = 0.f;
    bool  started = false;

    int findState(const std::string& name) const {
        for (size_t i = 0; i < states.size(); ++i)
            if (states[i].name == name) return static_cast<int>(i);
        return -1;
    }
    int findParam(const std::string& name) const {
        for (size_t i = 0; i < params.size(); ++i)
            if (params[i].name == name) return static_cast<int>(i);
        return -1;
    }
    const AnimState* currentState() const {
        return current >= 0 && current < static_cast<int>(states.size()) ? &states[current] : nullptr;
    }
};
