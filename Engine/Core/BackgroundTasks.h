#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>

// ══════════════════════════════════════════════════════════════════════════════
//  BackgroundTasks — ana döngüyü bekletmeyen arka plan işleri
//
//  JobSystem bir karenin İÇİNDE bölünüp beklenen işler içindir (fizik, gölge,
//  yol bulma). Burası karelerce sürebilen ve beklenmeyen işler içindir:
//  prosedürel harita üretimi, büyük kayıt dosyası, yapay zekâ planı, uzun bir
//  hesap. İş ayrı bir iş parçacığında çalışır; "bitti" geri çağrısı ANA iş
//  parçacığında, ana döngünün bir sonraki karesinin başında (pump) çağrılır —
//  sahneye ve bileşenlere yalnız orada dokunulur.
//
//  İş parçacıkları fizik işçilerinden ayrıdır (uzun bir iş fizik adımını
//  geciktirmez) ve ilk kullanımda kurulur: 2 tane, MYENGINE_BACKGROUND_THREADS
//  ile 1..8. İş istisna atarsa günlüğe yazılır, "bitti" çağrılmaz.
//
//      BackgroundTasks::run([girdi] { agirHesap(girdi); },
//                           [] { /* ana iş parçacığı: sonucu sahneye uygula */ });
//
//  Script'ten: Script::runInBackground (sonuç döndürebilir, script silinirse
//  geri çağrı düşer).
// ══════════════════════════════════════════════════════════════════════════════
namespace BackgroundTasks {

using TaskId = std::uint64_t;

// İşi kuyruğa koyar. done (varsa) iş bitince ana iş parçacığında, pump'ta çalışır.
TaskId run(std::function<void()> work, std::function<void()> done = {});

// Ana iş parçacığı: bitmiş işlerin geri çağrıları (Application her karenin başında).
// maxCallbacks < 0 → hepsi. Çağrılan geri çağrı sayısını döndürür.
int pump(int maxCallbacks = -1);

// Kuyrukta bekleyen + çalışan + geri çağrısı bekleyen iş sayısı.
std::size_t pending();

// Kuyruk ve çalışan işler bitene kadar bekler (testler, kapanış); geri
// çağrılar pump'ta çalışır. Süre dolarsa false.
bool waitIdle(double timeoutSeconds = 10.0);

// İş parçacığı sayısı (henüz kurulmadıysa kurulacak sayı).
int threadCount();

// Kapanış: kuyrukta bekleyen işler ve geri çağrılar atılır, çalışanlar beklenir.
// Sonra run yeniden çağrılırsa havuz yeniden kurulur.
void shutdown();

} // namespace BackgroundTasks
