#include "test_runner.h"

#include "Basedef.h"
#include "WydM/WydMConfig.h"

TEST_CASE(layout_core_persisted_structs_unchanged) {
    EXPECT_EQ(sizeof(STRUCT_ITEM), static_cast<size_t>(8));
    EXPECT_EQ(sizeof(STRUCT_MOB), static_cast<size_t>(1040));
    EXPECT_EQ(sizeof(STRUCT_ACCOUNTFILE), static_cast<size_t>(8792));
}

TEST_CASE(wydm_protocol_and_class_constants) {
    EXPECT_EQ(wydm::kProtocolExtensionFlag, static_cast<uint16_t>(0x4000));
    EXPECT_EQ(wydm::kMaxSupportedClasses, 5);
}
