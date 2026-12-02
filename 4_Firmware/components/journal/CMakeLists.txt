# The journal component: the debug log and the CAPTURE recording (bsk_journal.h).
# fr_encode is declared in PHY's private phy_common.h, hence the ../phy include path.
idf_component_register(
    SRCS "journal.c"
    INCLUDE_DIRS "../../include"
    PRIV_INCLUDE_DIRS "../phy"
    PRIV_REQUIRES phy)
