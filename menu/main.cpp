
#include <sal.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "unzip.h"
#include "zip.h"
#include "menu.h"
#include "snes9x.h"
#include "memmap.h"
#include "apu.h"
#include "gfx.h"
#include "soundux.h"
#include "snapshot.h"
#include "scaler.h"
#include <rs97_resume.h>

#define SNES_SCREEN_WIDTH  256
#define SNES_SCREEN_HEIGHT 192

#define FIXED_POINT 0x10000UL
#define FIXED_POINT_REMAINDER 0xffffUL
#define FIXED_POINT_SHIFT 16

static struct MENU_OPTIONS mMenuOptions;
static int mEmuScreenHeight;
static int mEmuScreenWidth;
static char mRomName[SAL_MAX_PATH]={""};
static u32 mLastRate=0;

static s8 mFpsDisplay[16]={""};
static s8 mVolumeDisplay[16]={""};
static s8 mQuickStateDisplay[16]={""};
static u32 mFps=0;
static u32 mLastTimer=0;
static u32 mEnterMenu=0;
static u32 mLoadRequested=0;
static u32 mSaveRequested=0;
static u32 mQuickStateTimer=0;
static u32 mVolumeTimer=0;
static u32 mVolumeDisplayTimer=0;
static u32 mFramesCleared=0;
static u32 mInMenu=0;
static int32 mBaseHMax=0;
static u32 mFracPhase=0;
static int mRs97SnapExit=0;
static int mRs97AutoResumePending=0;

static void build_rs97_resume_path(s8 *out, size_t out_sz)
{
	s8 fname[SAL_MAX_PATH], ext[SAL_MAX_PATH], dir[SAL_MAX_PATH], drv[16];
	_splitpath(mRomName, drv, dir, fname, ext);
	snprintf(out, out_sz, "%s%s%s.rs97resume.sv", sal_DirectoryGetHome(), SAL_DIR_SEP, fname);
}

static void build_rs97_slot_path(s8 *out, size_t out_sz, int slot)
{
	s8 fname[SAL_MAX_PATH], ext[SAL_MAX_PATH], dir[SAL_MAX_PATH], drv[16];
	_splitpath(mRomName, drv, dir, fname, ext);
	snprintf(out, out_sz, "%s%s%s.%s%d", sal_DirectoryGetHome(), SAL_DIR_SEP, fname, SAVESTATE_EXT, slot);
}

volatile bool argv_rom_loaded = false;

static int S9xCompareSDD1IndexEntries (const void *p1, const void *p2)
{
    return (*(uint32 *) p1 - *(uint32 *) p2);
}

bool JustifierOffscreen (void)
{
	return true;
}

void JustifierButtons (uint32&)
{
}

void S9xProcessSound (unsigned int)
{
}

extern "C"
{

void S9xExit ()
{
}

u32 SamplesDoneThisFrame = 0;

void S9xGenerateSound (void)
{
	so.err_counter += so.err_rate;
	if ((Settings.SoundSync >= 2 && so.err_counter >= FIXED_POINT)
	 || (Settings.SoundSync == 1 && so.err_counter >= FIXED_POINT * 128))
	{
		u32 SamplesThisRun = so.err_counter >> FIXED_POINT_SHIFT;
		so.err_counter &= FIXED_POINT_REMAINDER;
		sal_AudioGenerate(SamplesThisRun);
		SamplesDoneThisFrame += SamplesThisRun;
	}
}

void S9xSetPalette ()
{

}

void S9xExtraUsage ()
{
}

void S9xParseArg (char **argv, int &index, int argc)
{
}

bool8 S9xOpenSnapshotFile (const char *fname, bool8 read_only, STREAM *file)
{
	if (read_only)
	{
		if ((*file = OPEN_STREAM(fname,"rb")))
			return(TRUE);
	}
	else
	{
		if ((*file = OPEN_STREAM(fname,"w+b")))
			return(TRUE);
	}

	return (FALSE);
}

const char* S9xGetSnapshotDirectory (void)
{
	return sal_DirectoryGetHome();
}

void S9xCloseSnapshotFile (STREAM file)
{
	CLOSE_STREAM(file);
}

void S9xMessage (int /* type */, int /* number */, const char *message)
{
	//MenuMessageBox("PocketSnes has encountered an error",(s8*)message,"",MENU_MESSAGE_BOX_MODE_PAUSE);
}

void erk (void)
{
      S9xMessage (0,0, "Erk!");
}

const char *osd_GetPackDir(void)
{
      S9xMessage (0,0,"get pack dir");
      return ".";
}

void S9xLoadSDD1Data (void)
{

}

u16 IntermediateScreen[SNES_WIDTH * SNES_HEIGHT_EXTENDED];
SDL_Surface *image;
extern SDL_Surface *mScreen;

bool LastPAL; /* Whether the last frame's height was 239 (true) or 224. */

bool8_32 S9xInitUpdate ()
{
	if (mInMenu) return TRUE;

#ifdef GCW_ZERO
	/* In Interlaced mode (halfRes == 2), always render into persistent
	 * IntermediateScreen so alternating even/odd lines never flicker
	 * across double/triple-buffered SDL hardware pages. */
	if (mMenuOptions.fullScreen == 3 && mMenuOptions.halfRes != 2)
		GFX.Screen = (uint8*) mScreen->pixels;
	else
#endif
	GFX.Screen = (u8*) IntermediateScreen; /* replacement needed after loading the saved states menu */

	return TRUE;
}

#ifdef MIPS_XBURST
extern "C" void mxu_memcpy32(void *dst, const void *src, unsigned int nbytes);
extern int snes_use_mxu;
#endif

static inline void psnes_fast_copy(void *dst, const void *src, unsigned int nbytes)
{
#ifdef MIPS_XBURST
	if (snes_use_mxu && (nbytes & 31) == 0 && ((((uintptr_t)dst | (uintptr_t)src) & 3) == 0)) {
		mxu_memcpy32(dst, src, nbytes);
		return;
	}
#endif
	memcpy(dst, src, nbytes);
}

bool8_32 S9xDeinitUpdate (int Width, int Height, bool8_32)
{
	if(mInMenu) return TRUE;

	// After returning from the menu, clear the background of 3 frames.
	// This prevents remnants of the menu from appearing.
	if (mFramesCleared < 3)
	{
		sal_VideoClear(0);
		mFramesCleared++;
	}

	// If the height changed from 224 to 239, or from 239 to 224,
	// possibly change the resolution.
	bool PAL = !!(Memory.FillRAM[0x2133] & 4);
	if (PAL != LastPAL)
	{
		sal_VideoSetPAL(mMenuOptions.fullScreen, PAL);
		LastPAL = PAL;
	}

	/* Half-V Fast (Line-Doubled 112p): duplicate even scanlines to odd lines
	 * before scaling/flipping. */
	if (mMenuOptions.halfRes == 1)
	{
		u32 h = PAL ? SNES_HEIGHT_EXTENDED : SNES_HEIGHT;
		u32 lineBytes = SNES_WIDTH * sizeof(u16);
		u8 *fb = GFX.Screen;
		for (u32 y = 0; y + 1 < h; y += 2)
		{
			psnes_fast_copy(fb + (y + 1) * lineBytes, fb + y * lineBytes, lineBytes);
		}
	}

	switch (mMenuOptions.fullScreen)
	{
		case 3: /* Hardware scaling */
			if (mMenuOptions.halfRes == 2)
			{
				u32 h = PAL ? SNES_HEIGHT_EXTENDED : SNES_HEIGHT;
				u32 pitch = sal_VideoGetPitch();
				u8 *src = (u8*) IntermediateScreen;
				u8 *dst = (u8*) sal_VideoGetBuffer();
				if (pitch == SNES_WIDTH * sizeof(u16))
				{
					psnes_fast_copy(dst, src, h * SNES_WIDTH * sizeof(u16));
				}
				else
				{
					for (u32 y = 0; y < h; y++)
					{
						psnes_fast_copy(dst, src, SNES_WIDTH * sizeof(u16));
						src += SNES_WIDTH * sizeof(u16);
						dst += pitch;
					}
				}
			}
			break;

		case 0: /* No scaling */
		case 4: /* Crop scaling */
		{
			u32 h = PAL ? SNES_HEIGHT_EXTENDED : SNES_HEIGHT;
			u32 y, pitch = sal_VideoGetPitch();
			u8 *src = (u8*) IntermediateScreen, *dst = (u8*) sal_VideoGetBuffer();

			if (mMenuOptions.fullScreen == 4) { // crop; use ipu to center
				src += 23 * SNES_WIDTH * sizeof(u16);
				h -= 32;
			} else { // original; center on screen
				dst += ((sal_VideoGetWidth() - SNES_WIDTH) / 2) * sizeof(u16)
				     + ((sal_VideoGetHeight() - h) / 2) * pitch;
			}

			if (pitch == SNES_WIDTH * sizeof(u16))
			{
				psnes_fast_copy(dst, src, h * SNES_WIDTH * sizeof(u16));
			}
			else
			{
				for (y = 0; y < h; y++)
				{
					psnes_fast_copy(dst, src, SNES_WIDTH * sizeof(u16));
					src += SNES_WIDTH * sizeof(u16);
					dst += pitch;
				}
			}
			break;
		}
		case 1: /* Fast software scaling */
			if (PAL) {
				upscale_256x240_to_320x240((uint32_t*) sal_VideoGetBuffer(), (uint32_t*) IntermediateScreen, SNES_WIDTH);
			} else {
				upscale_256x224_to_320x240((uint32_t*) sal_VideoGetBuffer(), (uint32_t*) IntermediateScreen, SNES_WIDTH);
			}
			break;

		case 2: /* Smooth software scaling */
			if (PAL) {
				upscale_256x240_to_320x240_bilinearish((uint32_t*) sal_VideoGetBuffer() + 160, (uint32_t*) IntermediateScreen, SNES_WIDTH);
			} else {
				upscale_256x224_to_320x240_bilinearish((uint32_t*) sal_VideoGetBuffer() + 160, (uint32_t*) IntermediateScreen, SNES_WIDTH);
			}
			break;
	}

	u32 newTimer;
	if (mMenuOptions.showFps)
	{
		mFps++;
		newTimer=sal_TimerRead();
		if(newTimer-mLastTimer>Memory.ROMFramesPerSecond)
		{
			mLastTimer=newTimer;
			sprintf(mFpsDisplay,"%2d/%2d", mFps, Memory.ROMFramesPerSecond);
			mFps=0;
		}

		sal_VideoDrawRect(0,0,5*8,8,SAL_RGB(0,0,0));
		sal_VideoPrint(0,0,mFpsDisplay,SAL_RGB(31,31,31));
	}

	if(mVolumeDisplayTimer>0)
	{
		sal_VideoDrawRect(100,0,8*8,8,SAL_RGB(0,0,0));
		sal_VideoPrint(100,0,mVolumeDisplay,SAL_RGB(31,31,31));
	}

	if(mQuickStateTimer>0)
	{
		sal_VideoDrawRect(200,0,8*8,8,SAL_RGB(0,0,0));
		sal_VideoPrint(200,0,mQuickStateDisplay,SAL_RGB(31,31,31));
	}

	sal_VideoFlip(0);
	return TRUE;
}

const char *S9xGetFilename (const char *ex)
{
	static char dir [SAL_MAX_PATH];
	char fname [SAL_MAX_PATH];
	char ext [SAL_MAX_PATH];

	sal_DirectorySplitFilename(Memory.ROMFilename, dir, fname, ext);
	strcpy(dir, sal_DirectoryGetHome());
	sal_DirectoryCombine(dir,fname);
	strcat (dir, ex);

	return (dir);
}

extern struct SAVE_STATE mSaveState[10];
extern s32 saveno;

uint32 S9xReadJoypad (int which1)
{
	uint32 val=0x80000000;
	if (mInMenu || which1 > 1) return val;

	u32 joy = sal_InputPoll(which1);

	if (joy & SAL_INPUT_MENU) {
		mEnterMenu = 1;
		return val;
	} else if (joy & SAL_INPUT_QUICKLOAD) {
		LoadStateFile(mSaveState[saveno].fullFilename);
		return val;
	} else if (joy & SAL_INPUT_QUICKSAVE) {
		SaveStateFile(mSaveState[saveno].fullFilename);
		return val;
	}

#if 0
	if ((joy & SAL_INPUT_L)&&(joy & SAL_INPUT_R)&&(joy & SAL_INPUT_UP))
	{
		if(mVolumeTimer==0)
		{
			mMenuOptions.volume++;
			if(mMenuOptions.volume>31) mMenuOptions.volume=31;
			sal_AudioSetVolume(mMenuOptions.volume,mMenuOptions.volume);
			mVolumeTimer=5;
			mVolumeDisplayTimer=60;
			sprintf(mVolumeDisplay,"Vol: %d",mMenuOptions.volume);
		}
		return val;
	}

	if ((joy & SAL_INPUT_L)&&(joy & SAL_INPUT_R)&&(joy & SAL_INPUT_DOWN))
	{
		if(mVolumeTimer==0)
		{
			mMenuOptions.volume--;
			if(mMenuOptions.volume>31) mMenuOptions.volume=0;
			sal_AudioSetVolume(mMenuOptions.volume,mMenuOptions.volume);
			mVolumeTimer=5;
			mVolumeDisplayTimer=60;
			sprintf(mVolumeDisplay,"Vol: %d",mMenuOptions.volume);
		}
		return val;
	}
#endif

	if (joy & SAL_INPUT_Y) val |= SNES_Y_MASK;
	if (joy & SAL_INPUT_A) val |= SNES_A_MASK;
	if (joy & SAL_INPUT_B) val |= SNES_B_MASK;
	if (joy & SAL_INPUT_X) val |= SNES_X_MASK;

	if (joy & SAL_INPUT_UP) 	val |= SNES_UP_MASK;
	if (joy & SAL_INPUT_DOWN) 	val |= SNES_DOWN_MASK;
	if (joy & SAL_INPUT_LEFT) 	val |= SNES_LEFT_MASK;
	if (joy & SAL_INPUT_RIGHT)	val |= SNES_RIGHT_MASK;
	if (joy & SAL_INPUT_START) 	val |= SNES_START_MASK;
	if (joy & SAL_INPUT_SELECT) val |= SNES_SELECT_MASK;
	if (joy & SAL_INPUT_L) 		val |= SNES_TL_MASK;
	if (joy & SAL_INPUT_R) 		val |= SNES_TR_MASK;

	return val;
}

bool8 S9xReadMousePosition (int /* which1 */, int &/* x */, int & /* y */, uint32 & /* buttons */)
{
	S9xMessage (0,0,"read mouse");
	return (FALSE);
}

bool8 S9xReadSuperScopePosition (int & /* x */, int & /* y */, uint32 & /* buttons */)
{
      S9xMessage (0,0,"read scope");
      return (FALSE);
}

const char *S9xGetFilenameInc (const char *e)
{
     S9xMessage (0,0,"get filename inc");
     return e;
}

#define MAX_AUDIO_FRAMESKIP 5

void S9xSyncSpeed(void)
{
	if (IsPreviewingState())
		return;

	if (mMenuOptions.frameSkip == 7)
	{
		/* Fractional 1/4 (45fps NTSC): render 3, skip 1 */
		mFracPhase = (mFracPhase + 1) & 3;
		IPPU.RenderThisFrame = (mFracPhase != 0) ? TRUE : FALSE;
		IPPU.SkippedFrames = IPPU.RenderThisFrame ? 0 : 1;
	}
	else if (mMenuOptions.frameSkip == 8)
	{
		/* Fractional 1/3 (40fps NTSC): render 2, skip 1 */
		if (++mFracPhase >= 3) mFracPhase = 0;
		IPPU.RenderThisFrame = (mFracPhase != 0) ? TRUE : FALSE;
		IPPU.SkippedFrames = IPPU.RenderThisFrame ? 0 : 1;
	}
	else if (Settings.SkipFrames == AUTO_FRAMERATE)
	{
		u32 fill = sal_AudioGetBufferFillPermille();
		u32 maxConsec = (mMenuOptions.autoFsCap == 0) ? 1 :
		                (mMenuOptions.autoFsCap == 1) ? 2 : MAX_AUDIO_FRAMESKIP;
		bool wantSkip = false;

		if (mMenuOptions.autoFsCap == 2)
		{
			/* Legacy PocketSNES behavior */
			wantSkip = (sal_AudioGetFramesBuffered() < sal_AudioGetMinFrames())
			        && (IPPU.SkippedFrames + 1 < MAX_AUDIO_FRAMESKIP);
		}
		else if (fill < 150)
		{
			/* Critical underrun guard (<0.6 frames buffered): allow up to max(maxConsec, 2) */
			u32 emergCap = maxConsec < 2 ? 2 : maxConsec;
			wantSkip = (IPPU.SkippedFrames < emergCap);
		}
		else if (fill < 450)
		{
			/* Mild dip (<1.8 frames buffered): keep even cadence */
			u32 softCap = (fill >= 280) ? 1 : maxConsec;
			wantSkip = (IPPU.SkippedFrames < softCap);
		}

		if (wantSkip)
		{
			IPPU.SkippedFrames++;
			IPPU.RenderThisFrame = FALSE;
		}
		else
		{
			IPPU.RenderThisFrame = TRUE;
			IPPU.SkippedFrames = 0;
		}
	}
	else
	{
		if (++IPPU.SkippedFrames >= Settings.SkipFrames + 1)
		{
			IPPU.RenderThisFrame = TRUE;
			IPPU.SkippedFrames = 0;
		}
		else
		{
			IPPU.RenderThisFrame = FALSE;
		}
	}

	while (sal_AudioGetFramesBuffered() >= sal_AudioGetMaxFrames())
		sched_yield();
}

const char *S9xBasename (const char *f)
{
      const char *p;

      S9xMessage (0,0,"s9x base name");

      if ((p = strrchr (f, '/')) != NULL || (p = strrchr (f, '\\')) != NULL)
         return (p + 1);

      return (f);
}

void PSNESForceSaveSRAM (void)
{
	if(mRomName[0] != 0)
	{
		Memory.SaveSRAM ((s8*)S9xGetFilename (".srm"));
	}
}

void S9xSaveSRAM (int showWarning)
{
	if (CPU.SRAMModified)
	{
		if(!Memory.SaveSRAM ((s8*)S9xGetFilename (".srm")))
		{
			MenuMessageBox("Saving SRAM","Failed!","",MENU_MESSAGE_BOX_MODE_PAUSE);
		}
	}
	else if(showWarning)
	{
		MenuMessageBox("SRAM saving ignored","No changes have been made to SRAM","",MENU_MESSAGE_BOX_MODE_MSG);
	}
}



}

bool8_32 S9xOpenSoundDevice(int a, unsigned char b, int c)
{
	return TRUE;
}

void S9xAutoSaveSRAM (void)
{
	if (mMenuOptions.autoSaveSram)
	{
		Memory.SaveSRAM (S9xGetFilename (".srm"));
		// sync(); // Only sync at exit or with a ROM change
	}
}

void S9xLoadSRAM (void)
{
	Memory.LoadSRAM ((s8*)S9xGetFilename (".srm"));
}

static u32 LastAudioRate = 0;
static u32 LastStereo = 0;
static u32 LastHz = 0;

static
int Run(int sound)
{
  	int i;
	bool PAL = !!(Memory.FillRAM[0x2133] & 4);

	sal_VideoEnterGame(mMenuOptions.fullScreen, PAL, Memory.ROMFramesPerSecond);
	LastPAL = PAL;

	Settings.SoundSync = mMenuOptions.soundSync;
	Settings.SkipFrames = (mMenuOptions.frameSkip == 0) ? AUTO_FRAMERATE :
	                      (mMenuOptions.frameSkip <= 6) ? (mMenuOptions.frameSkip - 1) : 0;
	Settings.Transparency = mMenuOptions.noTransparency ? FALSE : TRUE;
	Settings.DisableSoundEcho = mMenuOptions.disableEcho ? TRUE : FALSE;
	Settings.InterpolatedSound = mMenuOptions.disableInterp ? FALSE : TRUE;

	if (GFX.HalfRes != mMenuOptions.halfRes)
	{
		GFX.HalfRes = mMenuOptions.halfRes;
		GFX.HalfResParity = 0;
		if (GFX.HalfRes == 2)
			memset(IntermediateScreen, 0, sizeof(IntermediateScreen));
	}

	static const unsigned int kCyclesPct[6] = { 100, 115, 130, 150, 75, 85 };
	unsigned int cycIdx = mMenuOptions.cyclesMode < 6 ? mMenuOptions.cyclesMode : 0;
	Settings.CyclesPercentage = kCyclesPct[cycIdx];
	if (mBaseHMax > 0)
	{
		Settings.H_Max = (cycIdx == 0) ? mBaseHMax : ((mBaseHMax * Settings.CyclesPercentage) / 100);
		Settings.HBlankStart = (256 * Settings.H_Max) / SNES_HCOUNTER_MAX;
	}

	mFracPhase = 0;
	sal_TimerInit(Settings.FrameTime);

	if (sound) {
		/*
		Settings.SoundPlaybackRate = mMenuOptions.soundRate;
		Settings.Stereo = mMenuOptions.stereo ? TRUE : FALSE;
		*/
#ifndef FOREVER_16_BIT_SOUND
		Settings.SixteenBitSound=true;
#endif

		if (LastAudioRate != mMenuOptions.soundRate || LastStereo != mMenuOptions.stereo || LastHz != Memory.ROMFramesPerSecond)
		{
			if (LastAudioRate != 0)
			{
				sal_AudioClose();
			}
			sal_AudioInit(mMenuOptions.soundRate, 16,
						mMenuOptions.stereo, Memory.ROMFramesPerSecond);

			S9xInitSound (mMenuOptions.soundRate,
						mMenuOptions.stereo, sal_AudioGetSamplesPerFrame() * sal_AudioGetBytesPerSample());
			S9xSetPlaybackRate(mMenuOptions.soundRate);
			LastAudioRate = mMenuOptions.soundRate;
			LastStereo = mMenuOptions.stereo;
			LastHz = Memory.ROMFramesPerSecond;
		}
		sal_AudioSetMuted(0);
		S9xSetEchoEnable(SoundData.echo_channel_enable);

	} else {
		sal_AudioSetMuted(1);
	}
	sal_AudioResume();

  	while(!mEnterMenu)
  	{
		//Run SNES for one glorious frame
		S9xMainLoop ();

		if (SamplesDoneThisFrame < sal_AudioGetSamplesPerFrame())
			sal_AudioGenerate(sal_AudioGetSamplesPerFrame() - SamplesDoneThisFrame);
		SamplesDoneThisFrame = 0;
		so.err_counter = 0;

		if (rs97_resume_consume_snapshot_req())
		{
			s8 rpath[SAL_MAX_PATH];
			build_rs97_resume_path(rpath, sizeof(rpath));
			sal_AudioPause();
			PSNESForceSaveSRAM();
			SaveStateFile(rpath);
			mRs97SnapExit = 1;
			mEnterMenu = 1;
			break;
		}
		{
			int rs_load = 0, rs_slot = 0;
			if (rs97_resume_consume_state_cmd(&rs_load, &rs_slot))
			{
				s8 spath[SAL_MAX_PATH];
				char tmsg[48];
				build_rs97_slot_path(spath, sizeof(spath), rs_slot);
				if (rs_load) {
					if (LoadStateFile(spath))
						snprintf(tmsg, sizeof(tmsg), "SNES Loaded Slot %d", rs_slot);
					else
						snprintf(tmsg, sizeof(tmsg), "SNES Slot %d Empty", rs_slot);
				} else {
					PSNESForceSaveSRAM();
					if (SaveStateFile(spath))
						snprintf(tmsg, sizeof(tmsg), "SNES Saved Slot %d", rs_slot);
					else
						snprintf(tmsg, sizeof(tmsg), "SNES Save Failed");
				}
				rs97_toast(tmsg);
			}
		}
  	}

	sal_AudioPause();

	sal_VideoExitGame();
	GFX.HalfRes = 0;
	GFX.HalfResParity = 0;

	mEnterMenu=0;
	return mEnterMenu;

}

static inline int RunSound(void)
{
	return Run(1);
}

static inline int RunNoSound(void)
{
	return Run(0);
}

static
int SnesRomLoad()
{
	char filename[SAL_MAX_PATH+1];
	int check;
	char text[256];
	FILE *stream=NULL;

	MenuMessageBox("Loading ROM...",mRomName,"",MENU_MESSAGE_BOX_MODE_MSG);
	if (!Memory.LoadROM (mRomName))
	{
		MenuMessageBox("Loading ROM",mRomName,"Failed!",MENU_MESSAGE_BOX_MODE_PAUSE);
		return SAL_ERROR;
	}

	S9xReset();
	S9xResetSound(1);
	S9xLoadSRAM();
	mBaseHMax = Settings.H_Max;
	return SAL_OK;
}

int SnesInit()
{
	ZeroMemory (&Settings, sizeof (Settings));

	Settings.JoystickEnabled = FALSE;
	Settings.SoundPlaybackRate = 44100;
	Settings.Stereo = TRUE;
	Settings.SoundBufferSize = 0;
	Settings.CyclesPercentage = 100;
	Settings.DisableSoundEcho = FALSE;
	Settings.APUEnabled = Settings.NextAPUEnabled = TRUE;
	Settings.H_Max = SNES_CYCLES_PER_SCANLINE;
	Settings.SkipFrames = AUTO_FRAMERATE;
	Settings.Shutdown = Settings.ShutdownMaster = TRUE;
	Settings.FrameTimePAL = 20000;
	Settings.FrameTimeNTSC = 16667;
	Settings.FrameTime = Settings.FrameTimeNTSC;
	// Settings.DisableSampleCaching = FALSE;
	Settings.DisableMasterVolume = TRUE;
	Settings.Mouse = FALSE;
	Settings.SuperScope = FALSE;
	Settings.MultiPlayer5 = FALSE;
	//	Settings.ControllerOption = SNES_MULTIPLAYER5;
	Settings.ControllerOption = 0;

	Settings.InterpolatedSound = TRUE;
	Settings.StarfoxHack = TRUE;

	Settings.ForceTransparency = FALSE;
	Settings.Transparency = TRUE;
#ifndef FOREVER_16_BIT
	Settings.SixteenBit = TRUE;
#endif

	Settings.SupportHiRes = FALSE;
	Settings.NetPlay = FALSE;
	Settings.ServerName [0] = 0;
	Settings.AutoSaveDelay = 1;
	Settings.ApplyCheats = TRUE;
	Settings.TurboMode = FALSE;
	Settings.TurboSkipFrames = 15;
	Settings.ThreadSound = FALSE;
	Settings.SoundSync = 1;
	Settings.FixFrequency = TRUE;
	//Settings.NoPatch = true;

	Settings.SuperFX = TRUE;
	Settings.DSP1Master = TRUE;
	Settings.SA1 = TRUE;
	Settings.C4 = TRUE;
	Settings.SDD1 = TRUE;

#ifdef GCW_ZERO
	if (mMenuOptions.fullScreen == 3) GFX.Screen = (uint8*) mScreen->pixels;
	else
#endif
	GFX.Screen = (u8*) IntermediateScreen; /* replacement needed after loading the saved states menu */

	GFX.RealPitch = GFX.Pitch = 256 * sizeof(u16);

	GFX.SubScreen = (uint8 *)malloc(GFX.RealPitch * 480 * 2);
	GFX.ZBuffer =  (uint8 *)malloc(GFX.RealPitch * 480 * 2);
	GFX.SubZBuffer = (uint8 *)malloc(GFX.RealPitch * 480 * 2);
	GFX.Delta = (GFX.SubScreen - GFX.Screen) >> 1;
	GFX.PPL = GFX.Pitch >> 1;
	GFX.PPLx2 = GFX.Pitch;
	GFX.ZPitch = GFX.Pitch >> 1;

	if (Settings.ForceNoTransparency)
         Settings.Transparency = FALSE;

#ifndef FOREVER_16_BIT
	if (Settings.Transparency)
         Settings.SixteenBit = TRUE;
#endif

	Settings.HBlankStart = (256 * Settings.H_Max) / SNES_HCOUNTER_MAX;

	if (!Memory.Init () || !S9xInitAPU())
	{
		S9xMessage (0,0,"Failed to init memory");
		return SAL_ERROR;
	}

	//S9xInitSound ();

	//S9xSetRenderPixelFormat (RGB565);
	S9xSetSoundMute (TRUE);

	if (!S9xGraphicsInit ())
	{
         	S9xMessage (0,0,"Failed to init graphics");
		return SAL_ERROR;
	}

	return SAL_OK;
}

void _makepath (char *path, const char *, const char *dir,
	const char *fname, const char *ext)
{
	if (dir && *dir)
	{
		strcpy (path, dir);
		strcat (path, "/");
	}
	else
	*path = 0;
	strcat (path, fname);
	if (ext && *ext)
	{
		strcat (path, ".");
		strcat (path, ext);
	}
}

void _splitpath (const char *path, char *drive, char *dir, char *fname,
	char *ext)
{
	*drive = 0;

	char *slash = strrchr ((char*)path, '/');
	if (!slash)
		slash = strrchr ((char*)path, '\\');

	char *dot = strrchr ((char*)path, '.');

	if (dot && slash && dot < slash)
		dot = NULL;

	if (!slash)
	{
		strcpy (dir, "");
		strcpy (fname, path);
		if (dot)
		{
			*(fname + (dot - path)) = 0;
			strcpy (ext, dot + 1);
		}
		else
			strcpy (ext, "");
	}
	else
	{
		strcpy (dir, path);
		*(dir + (slash - path)) = 0;
		strcpy (fname, slash + 1);
		if (dot)
		{
			*(fname + (dot - slash) - 1) = 0;
			strcpy (ext, dot + 1);
		}
		else
			strcpy (ext, "");
	}
}

extern "C"
{

int mainEntry(int argc, char* argv[])
{
	int ref = 0;

	s32 event=EVENT_NONE;

	sal_Init();
	sal_VideoInit(16);
	rs97_resume_init();
	mRs97AutoResumePending = rs97_resume_is_auto_resume();

	mRomName[0]=0;
	if (argc >= 2) {
 		strcpy(mRomName, argv[1]); // Record ROM name
		argv_rom_loaded = true;
	}

	MenuInit(sal_DirectoryGetHome(), &mMenuOptions);

	if(SnesInit() == SAL_ERROR)
	{
		sal_Reset();
		return 0;
	}

	while(1)
	{
		mInMenu=1;
		event=MenuRun(mRomName);
		mInMenu=0;

		if(event==EVENT_LOAD_ROM)
		{
			if (mRomName[0] != 0)
			{
				MenuMessageBox("Saving SRAM...","","",MENU_MESSAGE_BOX_MODE_MSG);
				PSNESForceSaveSRAM();
			}
			if(SnesRomLoad() == SAL_ERROR)
			{
				mRomName[0] = 0;
				MenuMessageBox("Failed to load ROM",mRomName,"Press any button to continue", MENU_MESSAGE_BOX_MODE_PAUSE);
				sal_Reset();
		    		return 0;
			}
			else
			{
				MenuMessageBox("Loading game settings...",mRomName,"",MENU_MESSAGE_BOX_MODE_MSG);
				LoadCurrentOptions();

				if (mRs97AutoResumePending)
				{
					s8 rpath[SAL_MAX_PATH];
					mRs97AutoResumePending = 0;
					build_rs97_resume_path(rpath, sizeof(rpath));
					if (sal_FileExists(rpath) == SAL_TRUE && LoadStateFile(rpath))
					{
						rs97_toast("Resumed SNES Snapshot");
					}
				}

				event=EVENT_RUN_ROM;
		  	}
		}

		if(event==EVENT_RESET_ROM)
		{
			S9xReset();
			event=EVENT_RUN_ROM;
		}

		if(event==EVENT_RUN_ROM)
		{
			sal_AudioSetVolume(mMenuOptions.volume,mMenuOptions.volume);
			sal_CpuSpeedSet(mMenuOptions.clockMhz);
			mFramesCleared = 0;
			if(mMenuOptions.soundEnabled)
				RunSound();
			else	RunNoSound();

			if (mRs97SnapExit) {
				event = EVENT_EXIT_APP;
			} else {
				event=EVENT_NONE;
			}
		}

		if(event==EVENT_EXIT_APP) break;
	}

	MenuMessageBox("Saving SRAM...","","",MENU_MESSAGE_BOX_MODE_MSG);
	PSNESForceSaveSRAM();

	S9xGraphicsDeinit();
	S9xDeinitAPU();
	Memory.Deinit();

	free(GFX.SubZBuffer);
	free(GFX.ZBuffer);
	free(GFX.SubScreen);
	GFX.SubZBuffer=NULL;
	GFX.ZBuffer=NULL;
	GFX.SubScreen=NULL;

	sal_Reset();
  	return 0;
}

}
