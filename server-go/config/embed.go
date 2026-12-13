package config

import _ "embed"

// DefaultQuestsJSON embeds server-go/config/quests.json so dbsrv-go always has
// the authoritative WYD M main quest catalog even inside minimal container images.
//
//go:embed quests.json
var DefaultQuestsJSON []byte
