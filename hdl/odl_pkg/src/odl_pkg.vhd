---------------------------------------------------------------------------------------------------
-- SPDX-License-Identifier: Apache-2.0 WITH SHL-2.1
-- Copyright (c) 2026 by Francois Retief
-- Authors: Francois Retief
---------------------------------------------------------------------------------------------------

---------------------------------------------------------------------------------------------------
-- Description
---------------------------------------------------------------------------------------------------
-- Common package of OpenDelivery: directive codes, condition codes and header fields of
-- CCSDS 727.0-B-5, and the functions that build a Class 1 PDU and the modular checksum.
--
-- Documentation: hdl/odl_pkg/docs/specification.md

---------------------------------------------------------------------------------------------------
-- Libraries
---------------------------------------------------------------------------------------------------
library ieee;
    use ieee.std_logic_1164.all;
    use ieee.numeric_std.all;

---------------------------------------------------------------------------------------------------
-- Package Header
---------------------------------------------------------------------------------------------------
package odl_pkg is

    -----------------------------------------------------------------------------------------------
    -- Octets. Octet 0 of a vector whose range starts at 0 is the first octet transmitted.
    -----------------------------------------------------------------------------------------------
    subtype Octet_t is std_logic_vector(7 downto 0);

    type OctetVec_t is array (natural range <>) of Octet_t;

    subtype Checksum_t is std_logic_vector(31 downto 0);

    constant NullChecksum_c : Checksum_t := (others => '0');

    -----------------------------------------------------------------------------------------------
    -- Fixed header (CFDP table 5-1). This core sends toward the file receiver, unacknowledged.
    -----------------------------------------------------------------------------------------------
    constant Version_c             : std_logic_vector(2 downto 0) := "001"; -- CFDP table 5-1
    constant PduFileDirective_c    : std_logic                    := '0';
    constant PduFileData_c         : std_logic                    := '1';
    constant DirectionToReceiver_c : std_logic                    := '0';
    constant ModeAcknowledged_c    : std_logic                    := '0';
    constant ModeUnacknowledged_c  : std_logic                    := '1';
    constant FixedHeaderOctets_c   : natural                      := 4;
    constant MaxEntityIdOctets_c   : natural                      := 8;
    constant MaxSeqOctets_c        : natural                      := 8;
    constant MaxHeaderOctets_c     : natural                      := 28; -- 4 + 8 + 8 + 8
    constant MaxDataFieldOctets_c  : natural                      := 65535;
    constant CrcOctets_c           : natural                      := 2;
    constant FssSmallOctets_c      : natural                      := 4;
    constant FssLargeOctets_c      : natural                      := 8;
    constant MaxLvOctets_c         : natural                      := 255;

    -- TUser of the PDU port (architecture section 6)
    constant PduUserWidth_c : natural := 2;
    constant PduUserType_c  : natural := 0; -- 0 directive, 1 file data
    constant PduUserEof_c   : natural := 1;

    -----------------------------------------------------------------------------------------------
    -- Directive codes (CFDP table 5-4)
    -----------------------------------------------------------------------------------------------
    constant DirectiveEof_c       : Octet_t := x"04";
    constant DirectiveFinished_c  : Octet_t := x"05";
    constant DirectiveAck_c       : Octet_t := x"06";
    constant DirectiveMetadata_c  : Octet_t := x"07";
    constant DirectiveNak_c       : Octet_t := x"08";
    constant DirectivePrompt_c    : Octet_t := x"09";
    constant DirectiveKeepAlive_c : Octet_t := x"0C";

    -----------------------------------------------------------------------------------------------
    -- Condition codes (CFDP table 5-5). Class 1 send uses No error and Cancel.request.
    -----------------------------------------------------------------------------------------------
    subtype Condition_t is std_logic_vector(3 downto 0);

    constant ConditionNoError_c       : Condition_t := "0000";
    constant ConditionAckLimit_c      : Condition_t := "0001";
    constant ConditionKeepAlive_c     : Condition_t := "0010";
    constant ConditionBadMode_c       : Condition_t := "0011";
    constant ConditionFilestore_c     : Condition_t := "0100";
    constant ConditionChecksum_c      : Condition_t := "0101";
    constant ConditionFileSize_c      : Condition_t := "0110";
    constant ConditionNakLimit_c      : Condition_t := "0111";
    constant ConditionInactivity_c    : Condition_t := "1000";
    constant ConditionFileStructure_c : Condition_t := "1001";
    constant ConditionCheckLimit_c    : Condition_t := "1010";
    constant ConditionChecksumType_c  : Condition_t := "1011";
    constant ConditionSuspend_c       : Condition_t := "1110";
    constant ConditionCancel_c        : Condition_t := "1111";

    -- Checksum type in the Metadata PDU (CFDP 4.2.2, table 5-9, annex C).
    -- Type 2 is CRC-32C. The EOF field carries whichever type the transaction selects.
    constant ChecksumModular_c : std_logic_vector(3 downto 0) := "0000";
    constant ChecksumCrc32c_c  : std_logic_vector(3 downto 0) := "0010";
    constant ChecksumNull_c    : std_logic_vector(3 downto 0) := "1111";

    -- Entity ID TLV (CFDP 5.4.6), carried by an EOF cancel
    constant TlvEntityId_c : Octet_t := x"06";

    -----------------------------------------------------------------------------------------------
    -- Lengths
    -----------------------------------------------------------------------------------------------
    -- Header length for the given entity ID and sequence number widths, each 1 to 8 octets
    function headerOctets (
        entityIdOctets : positive;
        seqOctets      : positive) return natural;

    -- 4 octets when largeFile is '0', 8 when it is '1' (CFDP 5.1.10)
    function fssOctets (largeFile : std_logic) return natural;

    -- True for a port width of 1, 2, 4 or 8 octets
    function dataWidthOk (dataOctets : natural) return boolean;

    -- Largest file-data segment that fits in the data field with the offset and the optional CRC,
    -- and is a multiple of 4 and of the port width (architecture D8)
    function maxSegmentOctets (
        largeFile  : std_logic;
        crc        : std_logic;
        dataOctets : positive) return natural;

    -- True when segmentOctets may be programmed for that width, file class and CRC
    function segmentAllowed (
        segmentOctets : natural;
        dataOctets    : positive;
        largeFile     : std_logic;
        crc           : std_logic) return boolean;

    -----------------------------------------------------------------------------------------------
    -- Header fields (CFDP table 5-1). Within an octet the most significant bit is transmitted first.
    -----------------------------------------------------------------------------------------------
    function headerByte0 (
        pduType   : std_logic;
        direction : std_logic;
        mode      : std_logic;
        crcFlag   : std_logic;
        largeFile : std_logic) return Octet_t;

    -- Length code of CFDP table 5-1: number of octets minus one
    function lengthCode (octets : positive) return std_logic_vector;

    function headerByte3 (
        entityIdOctets : positive;
        seqOctets      : positive) return Octet_t;

    -- First parameter octet of a Metadata PDU: closure requested is 0 (CFDP table 5-9)
    function metadataFlags (checksumType : std_logic_vector(3 downto 0)) return Octet_t;

    function hdrVersion (hdr : OctetVec_t) return std_logic_vector;
    function hdrPduType (hdr : OctetVec_t) return std_logic;
    function hdrDirection (hdr : OctetVec_t) return std_logic;
    function hdrMode (hdr : OctetVec_t) return std_logic;
    function hdrCrc (hdr : OctetVec_t) return std_logic;
    function hdrLargeFile (hdr : OctetVec_t) return std_logic;
    function hdrDataFieldLength (hdr : OctetVec_t) return natural;
    function hdrEntityIdOctets (hdr : OctetVec_t) return natural;
    function hdrSeqOctets (hdr : OctetVec_t) return natural;

    -- Whole header. sourceId, seqNum and destId contribute their least significant octets.
    function buildHeader (
        pduType         : std_logic;
        crcFlag         : std_logic;
        largeFile       : std_logic;
        dataFieldOctets : natural;
        entityIdOctets  : positive;
        seqOctets       : positive;
        sourceId        : unsigned;
        seqNum          : unsigned;
        destId          : unsigned) return OctetVec_t;

    -----------------------------------------------------------------------------------------------
    -- PDU data fields. A vector result has its first octet at index 0.
    -----------------------------------------------------------------------------------------------
    function buildMetadata (
        checksumType : std_logic_vector(3 downto 0);
        largeFile    : std_logic;
        fileSize     : unsigned;
        sourceName   : OctetVec_t;
        destName     : OctetVec_t) return OctetVec_t;

    function buildFileData (
        largeFile : std_logic;
        offset    : unsigned;
        data      : OctetVec_t) return OctetVec_t;

    -- Fault-location TLV is present for every condition other than No error (CFDP table 5-6)
    function buildEof (
        condition      : Condition_t;
        checksum       : Checksum_t;
        largeFile      : std_logic;
        fileSize       : unsigned;
        entityIdOctets : positive;
        faultEntity    : unsigned) return OctetVec_t;

    -- Header plus data field. The data field length in the header is field'length.
    function buildPdu (
        pduType        : std_logic;
        crcFlag        : std_logic;
        largeFile      : std_logic;
        entityIdOctets : positive;
        seqOctets      : positive;
        sourceId       : unsigned;
        seqNum         : unsigned;
        destId         : unsigned;
        field          : OctetVec_t) return OctetVec_t;

    -----------------------------------------------------------------------------------------------
    -- Modular checksum (CFDP 4.2.5). Words are big-endian from offset 0. A short tail is padded
    -- with zero octets on the right. The sum discards the carry out of the high octet.
    -----------------------------------------------------------------------------------------------
    function checksumAdd (
        sum  : Checksum_t;
        word : Checksum_t) return Checksum_t;

    function modularChecksum (data : OctetVec_t) return Checksum_t;

end package;

---------------------------------------------------------------------------------------------------
-- Package Body
---------------------------------------------------------------------------------------------------
package body odl_pkg is

    -- Least significant `octets` of value, most significant of those first
    procedure putBe (
        buf    : inout OctetVec_t;
        index  : inout natural;
        value  : in    unsigned;
        octets : in    natural) is
        variable Wide_v : unsigned(63 downto 0);
        variable Hi_v   : natural;
    begin

        Wide_v := resize(value, 64);

        for i in 0 to octets - 1 loop
            Hi_v       := 8 * (octets - 1 - i) + 7;
            buf(index) := Octet_t(Wide_v(Hi_v downto Hi_v - 7));
            index      := index + 1;
        end loop;

    end procedure;

    procedure putLv (
        buf   : inout OctetVec_t;
        index : inout natural;
        name  : in    OctetVec_t) is
    begin

        buf(index) := std_logic_vector(to_unsigned(name'length, 8));
        index      := index + 1;

        for i in name'range loop
            buf(index) := name(i);
            index      := index + 1;
        end loop;

    end procedure;

    function headerOctets (
        entityIdOctets : positive;
        seqOctets      : positive) return natural is
    begin

        return FixedHeaderOctets_c + 2 * entityIdOctets + seqOctets;

    end function;

    function fssOctets (largeFile : std_logic) return natural is
    begin

        if largeFile = '1' then
            return FssLargeOctets_c;
        end if;

        return FssSmallOctets_c;

    end function;

    function dataWidthOk (dataOctets : natural) return boolean is
    begin

        return dataOctets = 1 or dataOctets = 2 or dataOctets = 4 or dataOctets = 8;

    end function;

    function maxSegmentOctets (
        largeFile  : std_logic;
        crc        : std_logic;
        dataOctets : positive) return natural is
        variable Room_v : natural;
        variable Step_v : natural;
    begin

        Room_v := MaxDataFieldOctets_c - fssOctets(largeFile);

        if crc = '1' then
            Room_v := Room_v - CrcOctets_c;
        end if;

        Step_v := 4;

        if dataOctets = 8 then
            Step_v := 8;
        end if;

        return (Room_v / Step_v) * Step_v;

    end function;

    function segmentAllowed (
        segmentOctets : natural;
        dataOctets    : positive;
        largeFile     : std_logic;
        crc           : std_logic) return boolean is
        variable Step_v : natural;
    begin

        if not dataWidthOk(dataOctets) or segmentOctets = 0 then
            return false;
        end if;

        Step_v := 4;

        if dataOctets = 8 then
            Step_v := 8;
        end if;

        if segmentOctets mod Step_v /= 0 then
            return false;
        end if;

        return segmentOctets <= maxSegmentOctets(largeFile, crc, dataOctets);

    end function;

    function headerByte0 (
        pduType   : std_logic;
        direction : std_logic;
        mode      : std_logic;
        crcFlag   : std_logic;
        largeFile : std_logic) return Octet_t is
    begin

        return Version_c & pduType & direction & mode & crcFlag & largeFile;

    end function;

    function lengthCode (octets : positive) return std_logic_vector is
    begin

        return std_logic_vector(to_unsigned(octets - 1, 3));

    end function;

    function headerByte3 (
        entityIdOctets : positive;
        seqOctets      : positive) return Octet_t is
    begin
        -- Segmentation control and the segment metadata flag are 0 (CFDP 4.6.1.1.7)
        return '0' & lengthCode(entityIdOctets) & '0' & lengthCode(seqOctets);

    end function;

    function metadataFlags (checksumType : std_logic_vector(3 downto 0)) return Octet_t is
    begin

        return "0000" & checksumType;

    end function;

    function hdrVersion (hdr : OctetVec_t) return std_logic_vector is
    begin

        return hdr(hdr'left)(7 downto 5);

    end function;

    function hdrPduType (hdr : OctetVec_t) return std_logic is
    begin

        return hdr(hdr'left)(4);

    end function;

    function hdrDirection (hdr : OctetVec_t) return std_logic is
    begin

        return hdr(hdr'left)(3);

    end function;

    function hdrMode (hdr : OctetVec_t) return std_logic is
    begin

        return hdr(hdr'left)(2);

    end function;

    function hdrCrc (hdr : OctetVec_t) return std_logic is
    begin

        return hdr(hdr'left)(1);

    end function;

    function hdrLargeFile (hdr : OctetVec_t) return std_logic is
    begin

        return hdr(hdr'left)(0);

    end function;

    function hdrDataFieldLength (hdr : OctetVec_t) return natural is
    begin

        return to_integer(unsigned(hdr(hdr'left + 1))) * 256 + to_integer(unsigned(hdr(hdr'left + 2)));

    end function;

    function hdrEntityIdOctets (hdr : OctetVec_t) return natural is
    begin

        return to_integer(unsigned(hdr(hdr'left + 3)(6 downto 4))) + 1;

    end function;

    function hdrSeqOctets (hdr : OctetVec_t) return natural is
    begin

        return to_integer(unsigned(hdr(hdr'left + 3)(2 downto 0))) + 1;

    end function;

    function buildHeader (
        pduType         : std_logic;
        crcFlag         : std_logic;
        largeFile       : std_logic;
        dataFieldOctets : natural;
        entityIdOctets  : positive;
        seqOctets       : positive;
        sourceId        : unsigned;
        seqNum          : unsigned;
        destId          : unsigned) return OctetVec_t is
        constant Length_c : natural := headerOctets(entityIdOctets, seqOctets);
        variable Hdr_v    : OctetVec_t(0 to Length_c - 1);
        variable Index_v  : natural;
    begin

        Hdr_v(0) := headerByte0(pduType, DirectionToReceiver_c, ModeUnacknowledged_c, crcFlag, largeFile);
        Hdr_v(1) := std_logic_vector(to_unsigned(dataFieldOctets / 256, 8));
        Hdr_v(2) := std_logic_vector(to_unsigned(dataFieldOctets mod 256, 8));
        Hdr_v(3) := headerByte3(entityIdOctets, seqOctets);
        Index_v  := 4;
        putBe(Hdr_v, Index_v, sourceId, entityIdOctets);
        putBe(Hdr_v, Index_v, seqNum, seqOctets);
        putBe(Hdr_v, Index_v, destId, entityIdOctets);
        return Hdr_v;

    end function;

    function buildMetadata (
        checksumType : std_logic_vector(3 downto 0);
        largeFile    : std_logic;
        fileSize     : unsigned;
        sourceName   : OctetVec_t;
        destName     : OctetVec_t) return OctetVec_t is
        constant Fss_c   : natural := fssOctets(largeFile);
        constant Length_c : natural := 2 + Fss_c + 2 + sourceName'length + destName'length;
        variable Field_v : OctetVec_t(0 to Length_c - 1);
        variable Index_v : natural;
    begin

        Field_v(0) := DirectiveMetadata_c;
        Field_v(1) := metadataFlags(checksumType);
        Index_v    := 2;
        putBe(Field_v, Index_v, fileSize, Fss_c);
        putLv(Field_v, Index_v, sourceName);
        putLv(Field_v, Index_v, destName);
        return Field_v;

    end function;

    function buildFileData (
        largeFile : std_logic;
        offset    : unsigned;
        data      : OctetVec_t) return OctetVec_t is
        constant Fss_c   : natural := fssOctets(largeFile);
        variable Field_v : OctetVec_t(0 to Fss_c + data'length - 1);
        variable Index_v : natural := 0;
    begin

        putBe(Field_v, Index_v, offset, Fss_c);

        for i in data'range loop
            Field_v(Index_v) := data(i);
            Index_v          := Index_v + 1;
        end loop;

        return Field_v;

    end function;

    function buildEof (
        condition      : Condition_t;
        checksum       : Checksum_t;
        largeFile      : std_logic;
        fileSize       : unsigned;
        entityIdOctets : positive;
        faultEntity    : unsigned) return OctetVec_t is
        constant Fss_c    : natural := fssOctets(largeFile);
        variable Tlv_v    : natural := 0;
        variable Field_v  : OctetVec_t(0 to 2 + 4 + Fss_c + 2 + entityIdOctets - 1);
        variable Index_v  : natural;
    begin

        if condition /= ConditionNoError_c then
            Tlv_v := 2 + entityIdOctets;
        end if;

        Field_v  := (others => (others => '0'));
        Field_v(0) := DirectiveEof_c;
        Field_v(1) := condition & "0000";
        Index_v    := 2;
        putBe(Field_v, Index_v, unsigned(checksum), 4);
        putBe(Field_v, Index_v, fileSize, Fss_c);

        if Tlv_v > 0 then
            Field_v(Index_v) := TlvEntityId_c;
            Index_v          := Index_v + 1;
            Field_v(Index_v) := std_logic_vector(to_unsigned(entityIdOctets, 8));
            Index_v          := Index_v + 1;
            putBe(Field_v, Index_v, faultEntity, entityIdOctets);
        end if;

        return Field_v(0 to Index_v - 1);

    end function;

    function buildPdu (
        pduType        : std_logic;
        crcFlag        : std_logic;
        largeFile      : std_logic;
        entityIdOctets : positive;
        seqOctets      : positive;
        sourceId       : unsigned;
        seqNum         : unsigned;
        destId         : unsigned;
        field          : OctetVec_t) return OctetVec_t is
        constant Head_c  : natural := headerOctets(entityIdOctets, seqOctets);
        variable Pdu_v   : OctetVec_t(0 to Head_c + field'length - 1);
        variable Hdr_v   : OctetVec_t(0 to Head_c - 1);
        variable Index_v : natural := 0;
    begin

        Hdr_v := buildHeader(pduType, crcFlag, largeFile, field'length, entityIdOctets, seqOctets,
                             sourceId, seqNum, destId);

        for i in Hdr_v'range loop
            Pdu_v(Index_v) := Hdr_v(i);
            Index_v        := Index_v + 1;
        end loop;

        for i in field'range loop
            Pdu_v(Index_v) := field(i);
            Index_v        := Index_v + 1;
        end loop;

        return Pdu_v;

    end function;

    function checksumAdd (
        sum  : Checksum_t;
        word : Checksum_t) return Checksum_t is
    begin

        return std_logic_vector(unsigned(sum) + unsigned(word));

    end function;

    function modularChecksum (data : OctetVec_t) return Checksum_t is
        variable Sum_v  : Checksum_t := NullChecksum_c;
        variable Word_v : Checksum_t;
        variable Left_v : natural;
        variable At_v   : natural;
    begin

        Left_v := data'length;
        At_v   := data'left;

        while Left_v >= 4 loop
            Word_v := data(At_v) & data(At_v + 1) & data(At_v + 2) & data(At_v + 3);
            Sum_v  := checksumAdd(Sum_v, Word_v);
            At_v   := At_v + 4;
            Left_v := Left_v - 4;
        end loop;

        if Left_v > 0 then
            Word_v := (others => '0');
            Word_v(31 downto 24) := data(At_v);

            if Left_v > 1 then
                Word_v(23 downto 16) := data(At_v + 1);
            end if;

            if Left_v > 2 then
                Word_v(15 downto 8) := data(At_v + 2);
            end if;

            Sum_v := checksumAdd(Sum_v, Word_v);
        end if;

        return Sum_v;

    end function;

end package body;
