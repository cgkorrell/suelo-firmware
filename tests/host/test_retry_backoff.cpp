#include "services/RetryBackoff.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>
int main(){suelo::RetryBackoff b;for(auto expected:{30000U,60000U,120000U,240000U,300000U,300000U})assert(b.failure()==expected);b.reset();assert(b.failure()==30000);puts("PASS retry backoff");}
