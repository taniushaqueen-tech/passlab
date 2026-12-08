# ---- etapa 1: compilare ----
FROM ubuntu:24.04 AS build
RUN apt-get update \
    && apt-get install -y --no-install-recommends g++ make libssl-dev libcrypt-dev libargon2-dev \
    && rm -rf /var/lib/apt/lists/*
WORKDIR /app
COPY Makefile ./
COPY src ./src
RUN make

# ---- etapa 2: imaginea finală, mică, fără compilator ----
FROM ubuntu:24.04
RUN apt-get update \
    && apt-get install -y --no-install-recommends libssl3t64 libargon2-1 libcrypt1 \
    && rm -rf /var/lib/apt/lists/* \
    && useradd --system --uid 10001 app
WORKDIR /app
COPY --from=build /app/passlab ./passlab
COPY web ./web
USER app
ENV PORT=8080
EXPOSE 8080
CMD ["./passlab"]
