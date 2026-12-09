#pragma once
#include <stdint.h>
namespace suelo {
class RetryBackoff {
 unsigned streak_=0;
public:
 void reset(){streak_=0;}
 uint32_t failure(){if(streak_<5)++streak_;return streak_>=5?300000U:30000U<<(streak_-1);}
};
}
