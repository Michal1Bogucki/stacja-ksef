# Stacja KSeF (KSeF Station)

![Stacja KSeF](docs/screenshot.png)

Natywna aplikacja desktopowa (C++ / Qt Quick) dla zarządców nieruchomości obsługujących wiele wspólnot mieszkaniowych i podmiotów (Wielo-NIP) w polskim **Krajowym Systemie e-Faktur (KSeF 2.0)** — bez każdorazowego logowania i 2FA.

## Jak aplikacja eliminuje 2FA w KSeF 2.0?

Zamiast ręcznego logowania przez Profil Zaufany / mObywatel do każdego NIP-u z osobna, **Stacja KSeF** korzysta z oficjalnego API **KSeF 2.0 (`api/v2`)** w dwóch trybach:

1. **Certyfikat główny KSeF (Typ 1 — „Jeden certyfikat, wiele NIP-ów”)** *(zalecany)*:
   - Każda wspólnota jednorazowo nadaje uprawnienia na NIP zarządcy (w KSeF lub przez formularz `ZAW-FA`).
   - Zarządca wgrywa jeden certyfikat KSeF typu 1 (ważny do 2 lat, szyfrowany lokalnie w `AES-256-GCM`), a aplikacja automatycznie podpisuje żądania `AuthTokenRequest` (XAdES-BES) w kontekście kolejnych NIP-ów.
2. **Token KSeF dla pojedynczego podmiotu** *(opcja zapasowa)*:
   - Szyfrowany lokalnie (`AES-256-GCM`) i przesyłany przez `/api/v2/auth/ksef-token` (RSA-OAEP SHA-256) z automatycznymi alertami wygasania.

Szczegółowa analiza techniczna znajduje się w [docs/KSEF_AUTH_RESEARCH.md](docs/KSEF_AUTH_RESEARCH.md).

## Funkcje

- **Zarządzanie wieloma NIP-ami** (*wspólnoty mieszkaniowe*) w jednym panelu z walidacją polskiej sumy kontrolnej NIP.
- **Alerty wygasania** certyfikatu głównego oraz tokenów KSeF (wyróżnienie na liście i w pasku KPI).
- **Wspólna skrzynka odbiorcza faktur** dla wszystkich nieruchomości z wyszukiwaniem oraz filtrowaniem (typ: kosztowe/sprzedażowe, status: Nowa / Zatwierdzona / Opłacona).
- **Podgląd faktur FA(2)/FA(3)**, surowy podgląd **XML FA** oraz **UPO** (numer referencyjny sesji, data przyjęcia, skrót SHA-256) wraz z eksportem do HTML, XML i UPO XML.
- **Środowiska KSeF**: Tryb **Demo** (offline z przykładowymi polskimi wspólnotami), **KSeF Test** (`api-test.ksef.mf.gov.pl`) oraz **KSeF Produkcja** (`api.ksef.mf.gov.pl`).
- **Pełna obsługa języka polskiego (`PL`) i angielskiego (`EN`)** — automatycznie podąża za językiem systemu Omarchy oraz pozwala przełączyć język w górnym pasku.

## Skróty klawiszowe

| Klawisz | Działanie |
|---|---|
| `Spacja` | Synchronizuj wszystkie konta KSeF bez 2FA |
| `N` | Dodaj zarządzany podmiot (NIP) |
| `C` | Konfiguruj główny certyfikat KSeF (Typ 1) |
| `1` / `2` / `3` | Przełącz zakładkę: Podgląd / XML FA / UPO |
| `/` | Szukaj faktur |
| `?` | Pokaż lub ukryj skróty klawiszowe |
| `Q` | Zakończ aplikację |

## Obsługa systemów operacyjnych

- **Windows 11 (x64):** Natywne wsparcie motywu jasnego/ciemnego Windows 11, zaokrąglonych narożników, szyfrowanego sejfu powiązanego z `MachineGuid`, automatycznego wykrywania języka polskiego (`pl-PL`) oraz spakowanego pliku `ksefstation.exe` z ikoną (bez okna konsoli).
- **Linux / Omarchy:** Natywna integracja z motywem Omarchy, zaokrągleniem okien Hyprland i językiem systemu.

## Budowanie na Windows 11

Wymagania: Visual Studio 2022 (C++ Desktop), **Qt 6** (`msvc2022_64`), **CMake**, **OpenSSL 3 (Win64)**.

```powershell
.\scripts\build-windows.ps1 -QtDir "C:\Qt\6.8.3\msvc2022_64" -OpenSslRoot "C:\Program Files\OpenSSL-Win64"
```

Skrypt buduje wersję Release, uruchamia testy automatyczne i tworzy gotową paczkę przenośną `dist\KSeFStation-Windows11-x64.zip` (zawierającą `ksefstation.exe` oraz wszystkie wymagane biblioteki DLL — wystarczy rozpakować i uruchomić). Dodatkowo workflow GitHub Actions ([.github/workflows/windows.yml](.github/workflows/windows.yml)) buduje i publikuje gotowy artefakt `KSeFStation-Windows11-x64.zip` automatycznie na `windows-latest`.

## Budowanie i testy (Linux)

```bash
./bin/build
./bin/test
cmake --install build --prefix ~/.local
```
