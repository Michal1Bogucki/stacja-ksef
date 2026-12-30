# Stacja KSeF (KSeF Station) — BETA

> **Uwaga (Wersja BETA `v0.1.0-beta.1`):** Aplikacja znajduje się w fazie BETA. Przed użyciem na danych produkcyjnych przetestuj ją w wbudowanym trybie **Demo** oraz na środowisku **KSeF Test** (`api-test.ksef.mf.gov.pl`).

![Stacja KSeF](docs/screenshot.png)

Natywna aplikacja desktopowa (C++ / Qt Quick) do scentralizowanego zarządzania kontami w polskim **Krajowym Systemie e-Faktur (KSeF 2.0)** — stworzona dla zarządców nieruchomości i firm obsługujących wiele podmiotów (wspólnot mieszkaniowych, spółek, klientów) z jednego panelu.

## Scentralizowane zarządzanie wieloma kontami KSeF 2.0

**Stacja KSeF** łączy się z oficjalnym API **KSeF 2.0 (`/v2`)**, pozwalając obsługiwać dziesiątki podmiotów z jednej aplikacji w dwóch trybach uwierzytelniania:

1. **Certyfikat główny KSeF (Typ 1 — „Jeden certyfikat, wiele kont”)** *(zalecany)*:
   - Każda wspólnota lub klient jednorazowo nadaje uprawnienia na NIP zarządcy (w KSeF lub przez formularz `ZAW-FA`).
   - Zarządca wgrywa jeden certyfikat KSeF typu 1 (ważny do 2 lat, szyfrowany lokalnie przez Windows DPAPI / `AES-256-GCM`), a aplikacja automatycznie pobiera uprawnione podmioty i synchronizuje ich faktury.
2. **Token KSeF dla pojedynczego podmiotu** *(opcja zapasowa)*:
   - Szyfrowany lokalnie (Windows DPAPI / `AES-256-GCM`) i przesyłany przez `/v2/auth/ksef-token` (RSA-OAEP SHA-256) z automatycznymi alertami wygasania.

Szczegółowa analiza techniczna znajduje się w [docs/KSEF_AUTH_RESEARCH.md](docs/KSEF_AUTH_RESEARCH.md).

## Funkcje

- **Zarządzanie wieloma NIP-ami** (*wspólnoty mieszkaniowe*) w jednym panelu z walidacją polskiej sumy kontrolnej NIP.
- **Alerty wygasania** certyfikatu głównego oraz tokenów KSeF (wyróżnienie na liście i w pasku KPI).
- **Wspólna skrzynka odbiorcza faktur** dla wszystkich nieruchomości z wyszukiwaniem oraz filtrowaniem (typ: kosztowe/sprzedażowe, status: Nowa / Zatwierdzona / Opłacona).
- **Podgląd faktur FA(2)/FA(3)**, surowy podgląd **XML FA** oraz **UPO** (numer referencyjny sesji, data przyjęcia, skrót SHA-256) wraz z eksportem do HTML, XML i UPO XML.
- **Środowiska KSeF**: Tryb **Demo** (offline z przykładowymi polskimi wspólnotami), **KSeF Test** (`api-test.ksef.mf.gov.pl`) oraz **KSeF Produkcja** (`api.ksef.mf.gov.pl`).
- **Kreator pierwszego uruchomienia (Onboarding):** 3-krokowy kreator w języku polskim prowadzi przy pierwszym starcie przez wybór trybu Demo lub konfigurację własnego Certyfikatu Głównego (Typ 1) i pierwszego NIP-u wspólnoty (można go też otworzyć ponownie skrótem `O`).
- **Pełna obsługa języka polskiego (`PL`) jako domyślnego** oraz opcjonalnego angielskiego (`EN`) — przełącznik w górnym pasku zapamiętuje wybór.

## Skróty klawiszowe

| Klawisz | Działanie |
|---|---|
| `Spacja` | Synchronizuj wszystkie konta KSeF |
| `N` | Dodaj zarządzany podmiot (NIP) |
| `C` | Konfiguruj główny certyfikat KSeF (Typ 1) |
| `O` | Otwórz kreator pierwszego uruchomienia |
| `1` / `2` / `3` | Przełącz zakładkę: Podgląd / XML FA / UPO |
| `/` | Szukaj faktur |
| `?` | Pokaż lub ukryj skróty klawiszowe |
| `Q` | Zakończ aplikację |

## Obsługa systemów operacyjnych

- **Windows 11 (x64):** Natywne wsparcie motywu jasnego/ciemnego Windows 11, zaokrąglonych narożników, szyfrowanego sejfu powiązanego z `MachineGuid`, automatycznego wykrywania języka polskiego (`pl-PL`) oraz spakowanego pliku `ksefstation.exe` z ikoną (bez okna konsoli).
- **Linux / Omarchy:** Natywna integracja z motywem Omarchy, zaokrągleniem okien Hyprland i językiem systemu.

## Instalator i budowanie na Windows 11

Wymagania: Visual Studio 2022 (C++ Desktop), **Qt 6** (`msvc2022_64`), **CMake**, **OpenSSL 3 (Win64)** oraz **Inno Setup 6** (opcjonalnie, do wygenerowania instalatora `.exe`).

```powershell
.\scripts\build-windows.ps1 -QtDir "C:\Qt\6.8.3\msvc2022_64" -OpenSslRoot "C:\Program Files\OpenSSL-Win64"
```

Skrypt buduje wersję Release, uruchamia testy automatyczne i generuje:
- **Polski instalator Windows 11 (BETA):** `dist\StacjaKSeF-Setup-0.1.0-beta.1-x64.exe` (skrypt [installer/ksefstation.iss](installer/ksefstation.iss), domyślny język: **Polski**, skróty w Menu Start i na pulpicie, deinstalator w *Zainstalowane aplikacje*).
- **Paczkę przenośną (Portable ZIP):** `dist\KSeFStation-Windows11-x64.zip`.

Workflow GitHub Actions ([.github/workflows/windows.yml](.github/workflows/windows.yml)) buduje oba artefakty automatycznie na `windows-latest` i przy wypchnięciu taga `v*` publikuje **GitHub Pre-Release (BETA)** z gotowym instalatorem do pobrania.

## Współtwórcy (Contributors)

- **[@Michal1Bogucki](https://github.com/Michal1Bogucki)** — twórca i opiekun projektu
- **Antigravity (Google DeepMind)** — współtwórca AI (badanie API KSeF 2.0, implementacja C++/Qt Quick, szyfrowany sejf, kreator onboardingu, instalator Windows 11 i CI/CD)

## Budowanie i testy (Linux)

```bash
./bin/build
./bin/test
cmake --install build --prefix ~/.local
```
