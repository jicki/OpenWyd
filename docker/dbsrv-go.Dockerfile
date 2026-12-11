# syntax=docker/dockerfile:1.7

FROM golang:1.22-bookworm AS build

WORKDIR /src/server-go

COPY server-go/go.mod server-go/go.sum ./
RUN go mod download

COPY server-go/ ./
RUN CGO_ENABLED=0 GOOS=linux go build -trimpath -o /out/dbsrv-go ./cmd/dbsrv-go

FROM debian:bookworm-slim AS runtime

RUN apt-get update \
    && apt-get install -y --no-install-recommends \
        ca-certificates \
        tzdata \
        wget \
    && rm -rf /var/lib/apt/lists/* \
    && useradd --create-home --uid 10001 openwyd

COPY --from=build /out/dbsrv-go /opt/openwyd/bin/dbsrv-go
COPY --chown=openwyd:openwyd Servidor/Data/DBSrv/account /opt/openwyd/seed/DBSrv/account
COPY --chown=openwyd:openwyd Servidor/Data/Common/GuildInfo /opt/openwyd/seed/Common/GuildInfo

RUN chown -R openwyd:openwyd /opt/openwyd

USER openwyd
WORKDIR /opt/openwyd

ENV TZ=America/Sao_Paulo
EXPOSE 7514 7515

CMD ["/opt/openwyd/bin/dbsrv-go"]
