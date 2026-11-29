/* File: voice-win.cpp */
/* Purpose: Voice search for the command menu, using Windows' built-in
 * speech engine (SAPI 5).
 *
 * The recognizer only listens for a fixed list of phrases (command names,
 * their words, "back" and "cancel"), and only while the command menu is
 * open. A short, fixed vocabulary keeps recognition accurate and works
 * offline. If speech recognition is not available, voice search is simply
 * off and the menu works with the controller and keyboard as usual.
 */

#ifdef _MSC_VER

#include <windows.h>
#include <sapi.h>

#pragma comment(lib, "sapi.lib")
#pragma comment(lib, "ole32.lib")

extern "C"
{
	/* c-pad.c */
	void pad_voice_heard(const char *phrase);

	/* main-win.c */
	char voice_win_listen(const char **phrases, int num);
	void voice_win_stop(void);
	void voice_win_poll(void);
	void voice_win_shutdown(void);
}

static ISpRecognizer *voice_rec = NULL;
static ISpRecoContext *voice_ctx = NULL;
static ISpRecoGrammar *voice_gram = NULL;
static SPSTATEHANDLE voice_rule = NULL;
static bool voice_failed = false;	/* Don't retry a failed setup */
static bool voice_active = false;


/* The default object (recognizer, microphone) of a category */
static bool voice_default_token(const WCHAR *category, ISpObjectToken **token)
{
	ISpObjectTokenCategory *cat = NULL;
	WCHAR *id = NULL;
	bool ok = false;

	*token = NULL;
	if (SUCCEEDED(CoCreateInstance(CLSID_SpObjectTokenCategory, NULL, CLSCTX_ALL,
			IID_ISpObjectTokenCategory, (void **)&cat)) &&
		SUCCEEDED(cat->SetId(category, FALSE)) &&
		SUCCEEDED(cat->GetDefaultTokenId(&id)) &&
		SUCCEEDED(CoCreateInstance(CLSID_SpObjectToken, NULL, CLSCTX_ALL,
			IID_ISpObjectToken, (void **)token)) &&
		SUCCEEDED((*token)->SetId(NULL, id, FALSE)))
	{
		ok = true;
	}

	if (id) CoTaskMemFree(id);
	if (cat) cat->Release();
	if (!ok && *token)
	{
		(*token)->Release();
		*token = NULL;
	}
	return ok;
}

static bool voice_init(void)
{
	ISpObjectToken *token = NULL;
	bool ok = false;

	if (voice_rec) return true;
	if (voice_failed) return false;

	/* The client's GUI thread; an existing COM setup is fine too */
	CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);

	do
	{
		if (FAILED(CoCreateInstance(CLSID_SpInprocRecognizer, NULL, CLSCTX_ALL,
				IID_ISpRecognizer, (void **)&voice_rec))) break;

		/* Default recognizer (language) */
		if (!voice_default_token(SPCAT_RECOGNIZERS, &token)) break;
		voice_rec->SetRecognizer(token);
		token->Release();

		/* Default microphone */
		if (!voice_default_token(SPCAT_AUDIOIN, &token)) break;
		if (FAILED(voice_rec->SetInput(token, TRUE)))
		{
			token->Release();
			break;
		}
		token->Release();

		if (FAILED(voice_rec->CreateRecoContext(&voice_ctx))) break;
		voice_ctx->SetInterest(SPFEI(SPEI_RECOGNITION), SPFEI(SPEI_RECOGNITION));
		if (FAILED(voice_ctx->CreateGrammar(1, &voice_gram))) break;

		ok = true;
	} while (0);

	if (!ok)
	{
		voice_win_shutdown();
		voice_failed = true;
	}
	return ok;
}

/* Start listening for these phrases; returns 0 if voice is unavailable */
char voice_win_listen(const char **phrases, int num)
{
	int i;

	if (!voice_init()) return 0;

	voice_gram->SetRuleState(NULL, NULL, SPRS_INACTIVE);
	if (voice_rule) voice_gram->ClearRule(voice_rule);
	if (FAILED(voice_gram->GetRule(L"commands", 1,
			SPRAF_TopLevel | SPRAF_Active | SPRAF_Dynamic, TRUE, &voice_rule)))
		return 0;

	for (i = 0; i < num; i++)
	{
		WCHAR w[64];

		if (!MultiByteToWideChar(CP_ACP, 0, phrases[i], -1, w, 64)) continue;
		voice_gram->AddWordTransition(voice_rule, NULL, w, L" ", SPWT_LEXICAL, 1.0f, NULL);
	}

	if (FAILED(voice_gram->Commit(0))) return 0;
	voice_gram->SetRuleState(NULL, NULL, SPRS_ACTIVE);
	voice_rec->SetRecoState(SPRST_ACTIVE);
	voice_active = true;
	return 1;
}

/* Stop listening (and release the microphone) */
void voice_win_stop(void)
{
	if (!voice_rec) return;
	voice_active = false;
	voice_gram->SetRuleState(NULL, NULL, SPRS_INACTIVE);
	voice_rec->SetRecoState(SPRST_INACTIVE);
}

/* Called from the controller timer: hand recognized phrases to the game */
void voice_win_poll(void)
{
	SPEVENT ev;
	ULONG got = 0;

	if (!voice_ctx) return;

	while (voice_ctx->GetEvents(1, &ev, &got) == S_OK && got)
	{
		if (ev.eEventId == SPEI_RECOGNITION && voice_active &&
			ev.elParamType == SPET_LPARAM_IS_OBJECT && ev.lParam)
		{
			ISpRecoResult *res = (ISpRecoResult *)ev.lParam;
			SPPHRASE *phrase = NULL;
			WCHAR *text = NULL;
			bool confident = true;

			/* Ignore mumbles */
			if (SUCCEEDED(res->GetPhrase(&phrase)) && phrase)
			{
				if (phrase->Rule.Confidence == SP_LOW_CONFIDENCE) confident = false;
				CoTaskMemFree(phrase);
			}

			if (confident &&
				SUCCEEDED(res->GetText(SP_GETWHOLEPHRASE, SP_GETWHOLEPHRASE, TRUE, &text, NULL)) &&
				text)
			{
				char buf[80];

				if (WideCharToMultiByte(CP_ACP, 0, text, -1, buf, sizeof(buf), NULL, NULL))
					pad_voice_heard(buf);
				CoTaskMemFree(text);
			}
		}

		/* Free the event */
		if (ev.elParamType == SPET_LPARAM_IS_OBJECT && ev.lParam)
			((IUnknown *)ev.lParam)->Release();
		else if ((ev.elParamType == SPET_LPARAM_IS_POINTER ||
			ev.elParamType == SPET_LPARAM_IS_STRING) && ev.lParam)
			CoTaskMemFree((void *)ev.lParam);

		got = 0;
	}
}

void voice_win_shutdown(void)
{
	voice_active = false;
	voice_rule = NULL;
	if (voice_gram) { voice_gram->Release(); voice_gram = NULL; }
	if (voice_ctx) { voice_ctx->Release(); voice_ctx = NULL; }
	if (voice_rec) { voice_rec->Release(); voice_rec = NULL; }
}

#endif /* _MSC_VER */
