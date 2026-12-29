# KSeF 2.0 Multi-Account Authentication & Automation Research

## 1. Why You Currently Hit 2FA Every Time
In the official Ministry of Finance web portal (*Aplikacja Podatnika KSeF*), every **NIP** (each *wspólnota mieszkaniowa* / property entity) is treated as a separate taxpayer context. Logging in manually via Profil Zaufany / mObywatel / qualified signature forces interactive 2FA for every context switch.

**Do NOT automate the web UI (browser scraping / bypassing 2FA).** Instead, KSeF 2.0 provides an official **REST API (`api/v2`)** specifically designed for unattended, multi-NIP software (accounting offices, ERP systems, property managers).

---

## 2. Two Official Ways to Eliminate 2FA Completely

### Option A: Single Master KSeF Certificate (Type 1) — **Recommended**
This is the official **"One Certificate → Many NIPs"** (*Jeden certyfikat – wiele NIP-ów*) architecture in KSeF 2.0.

- **How it works:**
  1. Each managed entity (*wspólnota* / property owner) grants permissions once in KSeF (or via paper **ZAW-FA** if they lack a qualified seal) to your **property management company NIP** (or your PESEL), granting `InvoiceRead` / `InvoiceWrite` (and optionally delegation rights).
  2. You generate **one KSeF Certificate Type 1 (*Uwierzytelnienie*)** for your own entity in KSeF.
     - Valid for **up to 2 years**.
     - Stored as an encrypted key/certificate file on your dashboard server — **no USB dongle, no mObywatel, no SMS/2FA on login**.
  3. Your dashboard automatically switches **Context (`ContextIdentifier = <Client NIP>`)** for every property using that **same single certificate**.

- **Technical Flow (`api/v2`):**
  1. `POST /api/v2/auth/challenge` → returns `challenge` + `timestamp` (valid ~10 min).
  2. Build XML `AuthTokenRequest` (schema `schemat_auth_v2-0.xsd`) containing `challenge` and target `ContextIdentifier` (the specific *wspólnota*'s NIP).
  3. Sign the XML locally using **XAdES-BES** (enveloped/enveloping) with your KSeF Certificate Type 1.
  4. `POST /api/v2/auth/xades-signature` → returns `referenceNumber` + `authenticationToken`.
  5. Poll `GET /api/v2/auth/{referenceNumber}` until verified.
  6. `POST /api/v2/auth/token/redeem` → returns **`accessToken` (JWT)** + **`refreshToken`**.
  7. Use `Authorization: Bearer <accessToken>` for all invoice queries and downloads; refresh automatically with `refreshToken`.

### Option B: Per-Account KSeF Token — **Great Fallback**
If a particular *wspólnota* or client prefers not to grant NIP-level permissions and instead gives you a scoped token:

- **How it works:**
  1. Generate a KSeF token once per NIP with specific permissions (e.g., read invoices only).
  2. Store the token encrypted in the dashboard's vault.
- **Technical Flow (`api/v2`):**
  1. `POST /api/v2/auth/challenge` → get `challenge` + `timestamp`.
  2. Encrypt `token|timestamp` with the KSeF public key using **RSA-OAEP (SHA-256)**.
  3. `POST /api/v2/auth/ksef-token` → returns temporary token → redeem for JWT `accessToken` + `refreshToken`.
- **Token Validity Rules (Dz.U. 2026 poz. 1771):**
  - Tokens generated **before Jan 1, 2027**: valid until **Nov 30, 2027**.
  - Tokens generated **from Jan 1, 2027**: configurable up to **365 days** (defaults to **90 days** if no expiry is specified).

> **Recommendation for our Dashboard:** Support **both** Option A (Master Certificate Type 1) and Option B (Per-NIP KSeF Token), with automatic expiry alerts (e.g. 30/14/7 days before a certificate or token expires).

*(Note: If you also plan to issue invoices in offline/emergency mode, a **Type 2 Offline Certificate** is required separately for QR code signing.)*

---

## 3. Invoice Sync & Multi-Account Operations (`api/v2`)

| Operation | Endpoint | Notes |
|---|---|---|
| Query invoice metadata | `POST /api/v2/invoices/query/metadata` | Filter by `permanentStorageDate` / `invoicingDate` / `issueDate`. Max 250 items per page. Best for incremental sync. |
| Download single invoice XML | `GET /api/v2/invoices/ksef/{ksefNumber}` | Returns full FA(2)/FA(3) XML. |
| Bulk export (ZIP + metadata) | `POST /api/v2/invoices/exports` | Async ZIP export up to 10,000 invoices. |
| Check API rate limits | `GET /v2/rate-limits` | Use `X-Error-Format: problem-details` header for standardized errors. |

### Rate Limits & Sync Strategy
- KSeF enforces per-context rate limits. Recommended polling interval is **every 15+ minutes per NIP** using incremental `permanentStorageDate` cursors.
- Environments:
  - **Test (`api-test.ksef.mf.gov.pl`)** — safe sandbox for development & automated testing.
  - **Demo** — mirrors production rate limits.
  - **Production** — live taxpayer data.

---

## 4. Security & Architecture Essentials for the Dashboard
1. **Encrypted Credential Vault:** Private keys (Certificate Type 1) and KSeF tokens must be encrypted at rest (e.g., AES-256-GCM with a master passphrase/key).
2. **Polish Language Support (i18n):** Full Polish (`pl`) UI by default (with optional `en` toggle) — Polish terminology (*Wspólnota / Podmiot*, *NIP*, *Faktury kosztowe / sprzedażowe*, *UPO*, *Certyfikat KSeF*, *Token KSeF*, *Ważność uprawnień*).
3. **Background Sync Worker:** Queue-based per-NIP scheduler respecting KSeF rate limits, caching JWTs/refresh tokens and storing downloaded FA XML + parsed fields (supplier, amounts, due dates, bank account) locally for instant search, filtering, and export.
