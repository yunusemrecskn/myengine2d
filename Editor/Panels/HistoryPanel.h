#pragma once

class EditorHistory;

// ══════════════════════════════════════════════════════════════════════════════
//  HistoryPanel — geri alma geçmişi (C2.6)
//
//  Sahnenin adımları en eskiden en yeniye, etiketi ve saatiyle listelenir;
//  geri alınmış adımlar soluk görünür, kaydedilmiş adımın yanında "kayıtlı"
//  yazar. Bir adıma tıklamak sahneyi o hale getirir (aradaki adımlar tek
//  seferde geri alınır ya da yinelenir; EditorHistory::jump).
// ══════════════════════════════════════════════════════════════════════════════
class HistoryPanel {
public:
    // Tıklanan adımın sırası; tıklanmadıysa -1. enabled false iken (oyun
    // çalışıyor) liste yalnız gösterilir.
    int draw(const EditorHistory& history, bool* open, bool enabled);

private:
    unsigned long long m_shownStep = ~0ull;   // güncel adım değişince listeyi kaydır
};
