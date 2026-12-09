// app.cpp(화면·설정) 이 web.cpp 에 내주는 것. 모두 내부에서 잠금(hi_lock)을 잡는다.
#pragma once
#include "WString.h"

bool hi_app_ready();                                         // 설정을 읽었다(그 전엔 웹은 503)
String hi_page(bool fromAp);                                 // 설정 웹 양식(구조 AP 손님에게는 되돌리기만)
bool hi_auth_ok(const String &given);                        // 관리 비밀번호가 없거나 맞다
// 저장: 이름=값 목록(URL 디코딩된 것). 잘못이면 오류 문구, 맞으면 "" 를 돌려주고 다시 켤 준비.
String hi_save(const String (&keys)[16], const String (&vals)[16], int n);
