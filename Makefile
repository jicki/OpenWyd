DOCKER_BIN ?= /bin/docker
COMPOSE_PROJECT ?= openwyd-wydm-9090
COMPOSE_FILES   ?= -f compose.yaml -f compose.postgres.yaml -f compose.local9090.yaml
COMPOSE         := $(DOCKER_BIN) compose -p $(COMPOSE_PROJECT) $(COMPOSE_FILES)
WEB_URL         ?= http://127.0.0.1:9090/?assetMode=tiered&locale=zh

.PHONY: help up build restart down status health logs desktop desktop-debug

help:
	@echo "OpenWyd WYD M (isolated 0.0.0.0:9090 / network: openwyd_wydm_9090_net)"
	@echo ""
	@echo "  make up             Start stack (detached) and run health check"
	@echo "  make build          Build images and start stack"
	@echo "  make restart        Gracefully stop tmsrv->dbsrv, restart stack, and verify health"
	@echo "  make down           Gracefully stop tmsrv->dbsrv and remove containers/network (keeps volumes)"
	@echo "  make status         Show container status"
	@echo "  make health         Run full 5-service health check"
	@echo "  make logs           Tail container logs"
	@echo "  make desktop        Launch Electron desktop client against $(WEB_URL)"
	@echo "  make desktop-debug  Launch Electron desktop client with DevTools & verbose logs"

up:
	$(COMPOSE) up -d --wait
	@bash deploy/scripts/compose_ops.sh --project $(COMPOSE_PROJECT) health

build:
	$(COMPOSE) up -d --build --wait
	@bash deploy/scripts/compose_ops.sh --project $(COMPOSE_PROJECT) health

restart:
	$(COMPOSE) stop -t 30 tmsrv
	$(COMPOSE) stop -t 30 dbsrv
	$(COMPOSE) up -d --wait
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
