# syntax=docker/dockerfile:1.7

FROM golang:1.22-bookworm AS build

WORKDIR /src/server-go

COPY server-go/go.mod server-go/go.sum ./
RUN go mod download

COPY server-go/ ./
RUN CGO_ENABLED=0 GOOS=linux go build -trimpath -o /out/gateway-go ./cmd/gateway-go

FROM debian:bookworm-slim AS runtime

RUN apt-get update \
    && apt-get install -y --no-install-recommends \
        ca-certificates \
        tzdata \
        wget \
    && rm -rf /var/lib/apt/lists/* \
    && groupadd --gid 10001 openwyd \
    && useradd --create-home --uid 10001 --gid 10001 openwyd

COPY --from=build /out/gateway-go /opt/openwyd/bin/gateway-go

RUN chown -R openwyd:openwyd /opt/openwyd

USER 10001:10001
WORKDIR /opt/openwyd

ENV TZ=America/Sao_Paulo
EXPOSE 8282

CMD ["/opt/openwyd/bin/gateway-go"]
