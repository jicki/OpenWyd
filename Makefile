DOCKER_BIN ?= /bin/docker
COMPOSE_PROJECT ?= openwyd-wydm-9090
COMPOSE_FILES   ?= -f compose.yaml -f compose.postgres.yaml -f compose.local9090.yaml
COMPOSE         := $(DOCKER_BIN) compose -p $(COMPOSE_PROJECT) $(COMPOSE_FILES)
PULL_POLICY     ?= never
BUILD_FLAGS     ?= --build
WEB_URL         ?= http://127.0.0.1:9090/?assetMode=tiered&locale=zh
IMAGE_ARCHIVE   ?= /tmp/openwyd-images.tar

.PHONY: help up up-fast build restart down status health logs desktop desktop-debug export-images import-images

help:
	@echo "OpenWyd WYD M (isolated 0.0.0.0:9090 / network: openwyd_wydm_9090_net)"
	@echo ""
	@echo "  make up             Build changed images (--build), start stack (--pull $(PULL_POLICY)), and verify health"
	@echo "  make up-fast        Start stack without rebuilding images"
	@echo "  make build          Force rebuild all images (--no-cache) and start stack"
	@echo "  make restart        Gracefully stop tmsrv->dbsrv, rebuild changed images, restart stack, and verify health"
	@echo "  make down           Gracefully stop tmsrv->dbsrv and remove containers/network (keeps volumes)"
	@echo "  make status         Show container status"
	@echo "  make health         Run full 5-service health check"
	@echo "  make logs           Tail container logs"
	@echo "  make desktop        Launch Electron desktop client against $(WEB_URL)"
	@echo "  make desktop-debug  Launch Electron desktop client with DevTools & verbose logs"
	@echo "  make export-images  Save all 5 local Docker images to $(IMAGE_ARCHIVE) for offline transfer"
	@echo "  make import-images  Load Docker images from $(IMAGE_ARCHIVE)"

up:
	$(COMPOSE) up -d $(BUILD_FLAGS) --wait --pull $(PULL_POLICY)
	@bash deploy/scripts/compose_ops.sh --project $(COMPOSE_PROJECT) health

up-fast:
	$(COMPOSE) up -d --wait --pull $(PULL_POLICY)
	@bash deploy/scripts/compose_ops.sh --project $(COMPOSE_PROJECT) health

build:
	$(COMPOSE) build --no-cache
	$(COMPOSE) up -d --force-recreate --wait --pull $(PULL_POLICY)
	@bash deploy/scripts/compose_ops.sh --project $(COMPOSE_PROJECT) health

restart:
	$(COMPOSE) stop -t 30 tmsrv
	$(COMPOSE) stop -t 30 dbsrv
	$(COMPOSE) up -d $(BUILD_FLAGS) --wait --pull $(PULL_POLICY)
	@bash deploy/scripts/compose_ops.sh --project $(COMPOSE_PROJECT) health

down:
	-$(COMPOSE) stop -t 30 tmsrv
	-$(COMPOSE) stop -t 30 dbsrv
	$(COMPOSE) down

status:
	$(COMPOSE) ps

health:
	@bash deploy/scripts/compose_ops.sh --project $(COMPOSE_PROJECT) health

logs:
	$(COMPOSE) logs -f --tail=100

desktop:
	cd desktop && OPENWYD_CLIENT_URL="$(WEB_URL)" npm run start:linux

desktop-debug:
	cd desktop && OPENWYD_CLIENT_URL="$(WEB_URL)" npm run debug

export-images:
	$(DOCKER_BIN) save -o "$(IMAGE_ARCHIVE)" \
		postgres:16-alpine \
		openwyd-dbsrv-go:local \
		openwyd-server:local \
		openwyd-wsproxy:local \
		openwyd-web:local
	@ls -lh "$(IMAGE_ARCHIVE)"

import-images:
	$(DOCKER_BIN) load -i "$(IMAGE_ARCHIVE)"
