#pragma once
#include "CloudSample.h"
#include <stddef.h>
#include <stdint.h>
namespace suelo {
// All methods execute only inside the SD worker while it owns the filesystem lease.
// Never remove historical segments. The acknowledged cursor is not a deletion marker.
struct JournalCursor {
 uint32_t generation=0,segment=0,start=0,end=0;
 char recordId[48]{};
};
struct JournalBatch {
 JournalCursor before{},after{};
 unsigned count=0;
 uint32_t partialTails=0;
 CloudSample rows[5]{};
};
class TelemetryJournal {
public:
 enum Error {OK=0, BAD_ID=-301, IO=-302, CORRUPT=-303, FULL=-304, CHECKPOINT=-305, CONFLICT=-306, BAD_ROW=-307};
 static constexpr size_t MAX_LINE=768;
 static constexpr uint32_t MAX_SEGMENT=999999,MAX_FILE=1048576;
 bool begin(const char* device);
 int append(const CloudSample& row);
 // One mounted SD transaction; written counts completed rows even on partial failure.
 int appendBatch(const CloudSample* rows,unsigned count,unsigned& written);
 int readBatch(JournalBatch& batch);
 int acknowledge(const JournalBatch& batch);
 static uint32_t crc32(const void*,size_t);
 static size_t encode(const CloudSample&,char*,size_t);
 static bool decode(char*,CloudSample&);
private:
 char device_[12]{};
 bool simple_=false;
 mutable bool cursorCached_=false;
 mutable JournalCursor cachedCursor_{};
 void path(char*,size_t,uint32_t) const;
 void checkpointPath(char*,size_t,bool) const;
 uint32_t lastSegment() const;
 bool validDevice(const CloudSample&) const;
 bool loadSlot(bool,JournalCursor&) const;
 JournalCursor loadCursor() const;
 bool verifyCursor(const JournalCursor&) const;
 int writeSlot(bool,const JournalCursor&) const;
};
}
