#pragma once
#include <freertos/FreeRTOS.h>
#include <deque>
#include <vector>
#include <cstring>
struct MockQueue {unsigned capacity;size_t width;std::deque<std::vector<uint8_t>> items;};
using QueueHandle_t=MockQueue*;
inline QueueHandle_t xQueueCreate(unsigned n,size_t w){return new MockQueue{n,w,{}};}
inline void vQueueDelete(QueueHandle_t q){delete q;}
inline int xQueueSend(QueueHandle_t q,const void* p,uint32_t){if(!q||q->items.size()>=q->capacity)return 0;auto b=static_cast<const uint8_t*>(p);q->items.emplace_back(b,b+q->width);return pdPASS;}
inline int xQueuePeek(QueueHandle_t q,void* p,uint32_t){if(!q||q->items.empty())return 0;memcpy(p,q->items.front().data(),q->width);return pdPASS;}
inline int xQueueReceive(QueueHandle_t q,void* p,uint32_t t){if(!xQueuePeek(q,p,t))return 0;q->items.pop_front();return pdPASS;}
inline unsigned uxQueueMessagesWaiting(QueueHandle_t q){return q?unsigned(q->items.size()):0;}
inline int xQueueReset(QueueHandle_t q){q->items.clear();return pdPASS;}
inline int xQueueOverwrite(QueueHandle_t q,const void* p){xQueueReset(q);return xQueueSend(q,p,0);}
