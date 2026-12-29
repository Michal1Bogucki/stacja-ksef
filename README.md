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

## Budowanie i testy

```bash
./bin/build
./bin/test
cmake --install build --prefix ~/.local
```
