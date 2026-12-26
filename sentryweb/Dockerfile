# Multi-stage ultra-lightweight Dockerfile for Raspberry Pi 3 (arm/v7, arm64) & amd64
FROM --platform=$BUILDPLATFORM golang:1.24-alpine AS builder

ARG TARGETOS=linux
ARG TARGETARCH=arm
ARG TARGETVARIANT=v7

WORKDIR /src
COPY go.mod go.sum ./
RUN go mod download

COPY . .

RUN GOARM_VAL="" && \
    if [ "$TARGETARCH" = "arm" ]; then GOARM_VAL="${TARGETVARIANT#v}"; fi && \
    CGO_ENABLED=0 GOOS=$TARGETOS GOARCH=$TARGETARCH GOARM=$GOARM_VAL \
    go build -trimpath -ldflags="-s -w" -o /out/sentryweb .

# Final minimal image (~20-25 MB)
FROM alpine:3.20

RUN apk add --no-cache ca-certificates tzdata libarchive-tools 7zip && \
    (apk add --no-cache unrar || true) && \
    mkdir -p /data /library /tmp/cbr_cache

COPY --from=builder /out/sentryweb /usr/local/bin/sentryweb

ENV GOMEMLIMIT=300MiB \
    TZ=America/Sao_Paulo \
    SENTRY_PORT=8080 \
    SENTRY_DATA_DIR=/data \
    SENTRY_DEFAULT_LIBRARY=/library \
    SENTRY_CBR_TMP=/tmp/cbr_cache

EXPOSE 8080

VOLUME ["/data", "/library"]

ENTRYPOINT ["/usr/local/bin/sentryweb"]
