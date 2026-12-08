# PassLab – generare, validare și hashing de parole (C++)

Aplicație web cu backend în C++ (server HTTP propriu, fără framework-uri) și o pagină simplă
în `web/`. Designul final se poate schimba doar din `web/style.css` și `web/index.html`,
fără a atinge algoritmii.

## Rulare locală

Cerințe: `g++` (C++20), `make`, OpenSSL (`libssl-dev`).

```bash
make
./passlab            # pornește pe http://localhost:8080
PORT=9000 ./passlab  # alt port
```

## Algoritmii și de ce au fost aleși

| Etapă | Algoritm | De ce se potrivește |
|---|---|---|
| Generare | **CSPRNG** (OpenSSL `RAND_bytes`) + eșantionare prin respingere | Aleatoriu criptografic sigur, fără bias modulo |
| Generare | **Metoda greedy** | Întâi se satisfac constrângerile (câte un caracter din fiecare clasă, pe poziții aleatorii), apoi fiecare poziție liberă primește local un caracter admisibil (diferit de vecini), fără revenire |
| Validare | **Entropie Shannon** + entropie de alfabet | Măsuri clasice de complexitate |
| Validare | **Evaluare în stil zxcvbn** | Aceeași metodă ca zxcvbn: recunoaștere de tipare (dicționar, l33t, taste vecine, secvențe, ani, repetiții), estimarea numărului de încercări pe descompunerea cea mai ieftină și scor 0–4. Este o implementare proprie, nu biblioteca oficială zxcvbn |
| Validare | **Programare dinamică** | `best[k]` = costul minim (în log2 de încercări) de a acoperi primele k caractere, ca un atacator care alege cea mai ieftină descompunere în tipare |
| Validare | **Floyd–Warshall** | Distanțe între toate perechile de taste QWERTY; taste la distanță 1 = vecine → detectează `qwerty`, `asdf`, `1qaz` |
| Validare | **Fibonacci** | Detectează șiruri numerice ca `11235813` |
| Îmbunătățire | **Metoda greedy** (`src/improver.cpp`) | Pornește de la parola utilizatorului și, la fiecare pas, păstrează definitiv cea mai bună dintre mai multe mutări candidate (inserare simbol/cifră/literă, inversare mare/mică, înlocuire), evaluate cu validatorul; pozițiile din interiorul tiparelor previzibile sunt preferate |
| Hashing | **Argon2id** (libargon2; m=32 MiB, t=3, p=1) | Hash lent și intensiv în memorie, rezistent la atacuri cu GPU; salt aleator de 16 octeți; formatul PHC standard |
| Hashing | **bcrypt** (cost 12, prin libcrypt) | Alternativă clasică bazată pe Blowfish; maximum 72 de octeți |
| Verificare | Recalcularea hash-ului + `CRYPTO_memcmp` | Algoritmul se recunoaște din prefixul hash-ului; compararea se face în timp constant |

Nu au fost folosiți Kruskal, Prim, Dijkstra și Simplex: nu au o problemă naturală în acest context
(nu există un graf ponderat de conectat sau o funcție liniară de optimizat), iar includerea lor ar fi fost artificială.

## API

| Metodă | Cale | Corp JSON |
|---|---|---|
| POST | `/api/generate` | `{length, lower, upper, digits, symbols, excludeAmbiguous}` |
| POST | `/api/validate` | `{password}` |
| POST | `/api/improve` | `{password}` – variante ajustate, mai puternice |
| POST | `/api/hash` | `{password}` |
| POST | `/api/verify` | `{password, hash}` |
| GET | `/api/health` | – |

## Publicare (ca profesorii să intre cu un link)

Cel mai simplu: **Render.com** (plan gratuit), cu `Dockerfile`-ul din proiect.

1. Creează un repository pe GitHub și încarcă tot folderul (`git init`, `git add .`, `git commit`, `git push`).
2. Pe render.com: **New → Web Service**, conectează repository-ul.
3. Alege **Runtime: Docker** (Render detectează `Dockerfile`-ul). Nu e nevoie de comenzi de build.
4. Apasă **Create Web Service**. După câteva minute primești un link `https://…onrender.com`, pe care îl dai profesorilor.

Note: HTTPS este oferit automat de platformă; pe planul gratuit serverul „adoarme" după inactivitate,
deci prima deschidere poate dura ~30–60 secunde. Serverul citește portul din variabila `PORT`.

## Limitări cunoscute

- Dicționarul de parole uzuale din `src/validator.cpp` este mic (~170 intrări). O parolă formată din cuvinte
  obișnuite care nu sunt în listă (ex. `correct horse battery staple`) este evaluată ca fiind aleatoare, deci prea optimist.
  Pentru rezultate realiste, extinde lista cu un dicționar real (de ex. primele 10 000 de parole uzuale).
- Argon2id folosește biblioteca `libargon2` (pachetul `libargon2-dev` la compilare, `libargon2-1` la rulare), iar bcrypt folosește `libcrypt`; ambele sunt instalate în `Dockerfile`. Local, pe Linux: `sudo apt install libargon2-dev libcrypt-dev libssl-dev`.
- Evaluarea în stil zxcvbn este implementată în `src/validator.cpp`, cu un dicționar mic; nu folosește biblioteca zxcvbn oficială și dicționarele ei.
- Parolele ajung la server în clar prin HTTPS (necesar pentru ca algoritmii să ruleze în C++). Nu introduce parole reale.
