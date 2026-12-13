package store

import (
	"testing"

	"openwyd/server-go/config"
)

func TestLoadQuestCatalogDefaultAndValidation(t *testing.T) {
	cat, err := LoadQuestCatalog(config.DefaultQuestsJSON)
	if err != nil {
		t.Fatalf("LoadQuestCatalog(default) failed: %v", err)
	}
	if len(cat.Quests) != 10 {
		t.Fatalf("expected 10 quests Q01..Q10, got %d", len(cat.Quests))
	}
	if cat.FirstQuestID != 1 {
		t.Fatalf("expected FirstQuestID=1, got %d", cat.FirstQuestID)
	}
	for id := int32(1); id <= 10; id++ {
		q, ok := cat.ByID[id]
		if !ok {
			t.Fatalf("missing quest id %d", id)
		}
		if q.TitleZh == "" {
			t.Fatalf("quest %d has empty TitleZh", id)
		}
		if q.TargetCount <= 0 {
			t.Fatalf("quest %d has invalid TargetCount=%d", id, q.TargetCount)
		}
	}

	// Reject duplicate IDs
	dupJSON := []byte(`{"quests":[
		{"id":1,"titleZh":"A","objectiveType":"talk_npc","targetCount":1,"targetX":2100,"targetY":2100,"warpAllowed":false,"rewardExp":10,"rewardGold":10,"nextQuestId":0},
		{"id":1,"titleZh":"B","objectiveType":"kill_mob","targetCount":2,"targetX":2100,"targetY":2100,"warpAllowed":false,"rewardExp":10,"rewardGold":10,"nextQuestId":0}
	]}`)
	if _, err := LoadQuestCatalog(dupJSON); err == nil {
		t.Fatalf("expected duplicate quest ID error, got nil")
	}

	// Reject invalid objectiveType
	badObjJSON := []byte(`{"quests":[
		{"id":1,"titleZh":"Bad","objectiveType":"fly_to_moon","targetCount":1,"targetX":2100,"targetY":2100,"warpAllowed":false,"rewardExp":10,"rewardGold":10,"nextQuestId":0}
	]}`)
	if _, err := LoadQuestCatalog(badObjJSON); err == nil {
		t.Fatalf("expected invalid objectiveType error, got nil")
	}
}

func TestQuestEventMatchingAndStateTransitions(t *testing.T) {
	cat, err := LoadQuestCatalog(config.DefaultQuestsJSON)
	if err != nil {
		t.Fatalf("LoadQuestCatalog failed: %v", err)
	}

	if !EventMatchesObjective("npc_interact", "talk_npc") {
		t.Fatal("npc_interact should match talk_npc")
	}
	if EventMatchesObjective("mob_kill", "talk_npc") {
		t.Fatal("mob_kill must not match talk_npc")
	}
	if !EventMatchesObjective("mob_kill", "kill_mob") {
		t.Fatal("mob_kill should match kill_mob")
	}
	if ObjectiveTypeCode("talk_npc") != 0 || ObjectiveTypeCode("kill_mob") != 1 || ObjectiveTypeCode("learn_skill") != 2 {
		t.Fatal("unexpected objective type code mapping")
	}

	// Verify Q01..Q05 disallow warp and Q06..Q10 allow warp
	for id := int32(1); id <= 5; id++ {
		if cat.ByID[id].WarpAllowed {
			t.Fatalf("quest %d should have warpAllowed=false", id)
		}
	}
	for id := int32(6); id <= 10; id++ {
		if !cat.ByID[id].WarpAllowed {
			t.Fatalf("quest %d should have warpAllowed=true", id)
		}
	}
}
