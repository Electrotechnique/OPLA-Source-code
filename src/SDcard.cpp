#include <SPI.h>
#include "FS.h"
#include "SD_MMC.h"

#include "typdedef.h"
#include "easysynth.h"
#include "Ihm.h"
#include "simple_delay.h"

#include "Nextion.h"

#define __SDCARD__
#include "SDCard.h"

void listDir(fs::FS &fs, const char * dirname, uint8_t levels){
    Serial.printf("Listing directory: %s\n", dirname);

    File root = fs.open(dirname);
    if(!root){
        Serial.println("Failed to open directory");
        return;
    }
    if(!root.isDirectory()){
        Serial.println("Not a directory");
        return;
    }

    File file = root.openNextFile();
    while(file){
        if(file.isDirectory()){
            Serial.print("  DIR : ");
            Serial.println(file.name());
            if(levels)
            {
                //listDir(fs, file.path(), levels -1);
            }
        } else {
            Serial.print("  FILE: ");
            Serial.print(file.name());
            Serial.print("  SIZE: ");
            Serial.println(file.size());
        }
        file = root.openNextFile();
    }
}

void createDir(fs::FS &fs, const char * path){
    Serial.printf("Creating Dir: %s\n", path);
    if(fs.mkdir(path)){
        Serial.println("Dir created");
    } else {
        Serial.println("mkdir failed");
    }
}

void removeDir(fs::FS &fs, const char * path){
    Serial.printf("Removing Dir: %s\n", path);
    if(fs.rmdir(path)){
        Serial.println("Dir removed");
    } else {
        Serial.println("rmdir failed");
    }
}

void readFile(fs::FS &fs, const char * path){
    Serial.printf("Reading file: %s\n", path);

    File file = fs.open(path);
    if(!file){
        Serial.println("Failed to open file for reading");
        return;
    }

    Serial.print("Read from file: ");
    while(file.available()){
        Serial.write(file.read());
    }
}

void writeFile(fs::FS &fs, const char * path, const char * message){
    Serial.printf("Writing file: %s\n", path);

    File file = fs.open(path, FILE_WRITE);
    if(!file){
        Serial.println("Failed to open file for writing");
        return;
    }
    if(file.print(message)){
        Serial.println("File written");
    } else {
        Serial.println("Write failed");
    }
}

void appendFile(fs::FS &fs, const char * path, const char * message){
    Serial.printf("Appending to file: %s\n", path);

    File file = fs.open(path, FILE_APPEND);
    if(!file){
        Serial.println("Failed to open file for appending");
        return;
    }
    if(file.print(message)){
        Serial.println("Message appended");
    } else {
        Serial.println("Append failed");
    }
}

void renameFile(fs::FS &fs, const char * path1, const char * path2){
    Serial.printf("Renaming file %s to %s\n", path1, path2);
    if (fs.rename(path1, path2)) {
        Serial.println("File renamed");
    } else {
        Serial.println("Rename failed");
    }
}

void deleteFile(fs::FS &fs, const char * path){
    Serial.printf("Deleting file: %s\n", path);
    if(fs.remove(path)){
        Serial.println("File deleted");
    } else {
        Serial.println("Delete failed");
    }
}

void testFileIO(fs::FS &fs, const char * path){
    File file = fs.open(path);
    static uint8_t buf[512];
    size_t len = 0;
    uint32_t start = millis();
    uint32_t end = start;
    if(file){
        len = file.size();
        size_t flen = len;
        start = millis();
        while(len){
            size_t toRead = len;
            if(toRead > 512){
                toRead = 512;
            }
            file.read(buf, toRead);
            len -= toRead;
        }
        end = millis() - start;
        Serial.printf("%u bytes read for %u ms\n", flen, end);
        file.close();
    } else {
        Serial.println("Failed to open file for reading");
    }


    file = fs.open(path, FILE_WRITE);
    if(!file){
        Serial.println("Failed to open file for writing");
        return;
    }

    size_t i;
    start = millis();
    for(i=0; i<2048; i++){
        file.write(buf, 512);
    }
    end = millis() - start;
    Serial.printf("%u bytes written for %u ms\n", 2048 * 512, end);
    file.close();
}

static uint8_t NamesLoadOk = 0;                         // At 1 when tabname can be written back to Names.txt
static uint8_t SoundApplied = 0;                        // At 1 once a sound has been applied to the synth
static uint8_t NameFileBuf[SDCARD_NAME_FILE_MAX];       // Names.txt read/write buffer (internal RAM, off the task stacks)

/***************************************************/
/* Build one Names.txt record from src             */
/* SDCARD_NAME_LEN printable chars padded with     */
/* spaces, then CR LF. src stops at NUL, CR or LF. */
/* src NULL gives a blank name                     */
/***************************************************/
static void SDCard_SetNameRecord(uint8_t *rec,const uint8_t *src,uint16_t len)
{
uint8_t c;

    if(src==NULL)
        len=0;
    for(uint8_t i=0;i<SDCARD_NAME_LEN;i++)
    {
        c=' ';
        if(i<len)
        {
            c=src[i];
            if(c==0x00 || c==0x0D || c==0x0A)
            {
                // End of the name
                len=i;
                c=' ';
            }
            else if(c<0x20 || c>0x7E || c==0x22)
            {
                // Not printable, or a quote that would break the Nextion command
                c=' ';
            }
        }
        rec[i]=c;
    }
    rec[SDCARD_NAME_LEN]=0x0D;
    rec[SDCARD_NAME_LEN+1]=0x0A;
}

/***************************************************/
/* Set all the names to blank                      */
/*                                                 */
/*                                                 */
/***************************************************/
static void SDCard_ClearSndName()
{
    for(uint8_t n=0;n<SDCARD_NAX_NAME;n++)
        SDCard_SetNameRecord(tabname+n*SDCARD_NAME_SIZE,NULL,0);
}

/***************************************************/
/* Read back a small file and compare it           */
/* Catches a card that mounts but then cannot      */
/* transfer data                                   */
/***************************************************/
static uint8_t SDCard_ReadBack(const char *path,const char *expect)
{
char buf[32];
size_t len=strlen(expect);
size_t rd=0;

    File file = SD_MMC.open(path,"rb");
    if(file)
    {
        rd=file.read((uint8_t*)buf,len);
        file.close();
    }
    if(rd==len && memcmp(buf,expect,len)==0)
    {
        Serial.printf("SD card read back OK\n");
        return(1);
    }
    Serial.printf("SD card read back FAILED: card not reliable, names not loaded\n");
    return(0);
}

/***************************************************/
/*                                                 */
/*                                                 */
/*                                                 */
/***************************************************/
uint8_t SDCard_Init(void)
{
    // Names memory, blank until Names.txt is loaded
    // (allocated first: the names are used even without a card)
    tabname = (uint8_t*)ps_malloc(SDCARD_TAB_NAME);
    if (tabname == NULL)
    {
        Serial.printf("No more heap memory!\n");
        while(1);
    }
    SDCard_ClearSndName();
    Serial.printf("---- AFTER PS_MALLOC NAME SOUNDS----\n");
    Serial.printf("Total PSRAM: %d\n", ESP.getPsramSize());
    Serial.printf("Free PSRAM: %d\n", ESP.getFreePsram());

    // 1 bit mode OK
    /*
    pinMode(2, INPUT_PULLUP);
    if(!SD_MMC.begin("/sdcard",true)) 
    {
        Serial.println("Card Mount 1 Bit Failed");
    }
    else
    {
        Serial.println("Card Mount 1 Bit OK");
    }
    */
    // 4 bit mode 
    
    pinMode(2, INPUT_PULLUP);
    if(!SD_MMC.begin()) 
    {
        Serial.println("Card Mount 4 Bits Failed");
    }
    else
    {
        Serial.println("Card Mount 4 Bits OK");
    }   

uint8_t cardType = SD_MMC.cardType();

    if(cardType == CARD_NONE){
        Serial.println("No SD_MMC card attached");
        return(1);
    }

    Serial.print("SD_MMC Card Type: ");
    if(cardType == CARD_MMC){
        Serial.println("MMC");
    } else if(cardType == CARD_SD){
        Serial.println("SDSC");
    } else if(cardType == CARD_SDHC){
        Serial.println("SDHC");
    } else {
        Serial.println("UNKNOWN");
    }

    uint64_t cardSize = SD_MMC.cardSize() / (1024 * 1024);
    Serial.printf("SD_MMC Card Size: %lluMB\n", cardSize);

    createDir(SD_MMC, "/sound");
    createDir(SD_MMC, "/AKWF");
    createDir(SD_MMC, "/System");

    writeFile(SD_MMC, "/sound/hello.txt", "Hello ");
    appendFile(SD_MMC, "/sound/hello.txt", "World!\n");
    readFile(SD_MMC, "/sound/hello.txt");

    Serial.printf("Total space: %lluMB\n", SD_MMC.totalBytes() / (1024 * 1024));
    Serial.printf("Used space: %lluMB\n", SD_MMC.usedBytes() / (1024 * 1024));

    // A card that cannot read back what was just written is reported as failed (SDCARD HS)
    if(!SDCard_ReadBack("/sound/hello.txt","Hello World!\n"))
        return(1);

    return(0);
}

/***************************************************/
/*                                                 */
/*                                                 */
/*                                                 */
/***************************************************/
void SDCard_SaveSound(uint8_t snd)
{
char path[30];
uint16_t wr;
unsigned int sz=sizeof(WorkSound);

    for(uint8_t s=0;s<MAX_SECTION;s++)
    {
        if(s != SECTION_MIDI)
        {
            for(uint8_t e=0;e<MAX_ENCODER;e++)
            {
                *Tab_Encoder[s][e].Data = fstoval(*Tab_Encoder[s][e].Data,Tab_Encoder[s][e].MinData,Tab_Encoder[s][e].MaxData,127);
            }
        }
    }


    sprintf(path,"/sound/%d.snd",snd);
    File file = SD_MMC.open(path,"wb");
    wr=file.write((uint8_t*)&WS,sz);
    file.close();
    Serial.printf("Save sound %d\n",snd);

    for(uint8_t s=0;s<MAX_SECTION;s++)
    {
        if(s != SECTION_MIDI)
        {
            for(uint8_t e=0;e<MAX_ENCODER;e++)
            {
                *Tab_Encoder[s][e].Data= valtofs(*Tab_Encoder[s][e].Data,Tab_Encoder[s][e].MinData,Tab_Encoder[s][e].MaxData,127);
            }
        }
    }

}

/***************************************************/
/*                                                 */
/*                                                 */
/*                                                 */
/***************************************************/
void SDCard_LoadSound(uint8_t snd,uint8_t source)
{
uint16_t wr;
char path[30];
unsigned int sz=sizeof(WorkSound);
int val;
int valrd;
size_t rd=0;
size_t want=0;
uint8_t loaded;
static WorkSound rdWS;

    // Read the sound first: a missing file or a failed read changes nothing
    sprintf(path,"/sound/%d.snd",snd);
    File file = SD_MMC.open(path,"rb");
    if(file)
    {
        // Sounds saved by older versions are shorter (fewer Reserved):
        // the part not in the file keeps its current value, as before
        memcpy((uint8_t*)&rdWS,(uint8_t*)&WS,sz);
        want=file.size();
        if(want>sz)
            want=sz;
        if(want>0)
            rd=file.read((uint8_t*)&rdWS,want);
        file.close();
    }
    loaded = (want>0 && rd==want);
    if(!loaded)
    {
        Serial.printf("Load sound %d FAILED: %s read %d of %d bytes\n",snd,path,(int)rd,(int)want);
        // WS holds converted values once applied: applying it again would convert it twice
        if(SoundApplied)
            return;
        // First load at boot: apply the current WS as before, so the synth is set up
        memcpy((uint8_t*)&rdWS,(uint8_t*)&WS,sz);
    }

    Delay_Reset();

    if(source==1)
    {
        sprintf(messnex,"page2.b%d.bco=0",oldCurrentSound);
        Nextion_Send(messnex);
        sprintf(messnex,"page2.b%d.pco=2024",oldCurrentSound);
        Nextion_Send(messnex);
    }

    LastSoundNumber = snd;
    SoundNameInc10 =   LastSoundNumber/10;
    CurrentSound = snd-SoundNameInc10*10;
    oldCurrentSound = CurrentSound; 

    // Set the page
    //SDCard_Display10SndName();

    memcpy((uint8_t*)&WS,(uint8_t*)&rdWS,sz);
    Serial.printf("Load sound %d\n",snd);

    IsLoadSound = 1;
    for(uint8_t s=0;s<MAX_SECTION;s++)
    {
        if(s != SECTION_MIDI)
        {
            for(uint8_t e=0;e<MAX_ENCODER;e++)
            {
                // Read the absolut value  -24 to 24 for transpose
                val = *Tab_Encoder[s][e].Data;
                if(Tab_Encoder[s][e].Type==TYPE_DATA)
                {
                    valrd = *Tab_Encoder[s][e].Data;
                    *Tab_Encoder[s][e].Data= valtofs(*Tab_Encoder[s][e].Data,Tab_Encoder[s][e].MinData,Tab_Encoder[s][e].MaxData,127);
                    val = fstoval(*Tab_Encoder[s][e].Data,Tab_Encoder[s][e].MinData,Tab_Encoder[s][e].MaxData,127);
                    //Serial.printf("S %02d E %02d Min %04d Max %04d Read %04d Fs %04d Val %04d\r\n",s,e,Tab_Encoder[s][e].MinData,Tab_Encoder[s][e].MaxData,valrd,*Tab_Encoder[s][e].Data,val);
                }
                Tab_Encoder[s][e].ptrfunctValueChange(val);
            }
        }
    }
    IsLoadSound = 0;
    SoundApplied = 1;
    // To overwrite the max poly if delay =0
    Fct_Ch_DlAmount(WS.DelayAmount);

    // Update sound name and number for the different pages
    SDCard_ReadSndName(snd);
    sprintf(messnex,"page0.Setup_Name.txt=%c%s%c",0x22,SndName,0x22);
    Nextion_Send(messnex);
    sprintf(messnex,"page0.Setup_Number.txt=%c%02d%c",0x22,snd,0x22);
    Nextion_Send(messnex);

    sprintf(messnex,"page2.Setup_Name.txt=%c%s%c",0x22,SndName,0x22);
    Nextion_Send(messnex);
    sprintf(messnex,"page2.Setup_Number.txt=%c%02d%c",0x22,snd,0x22);
    Nextion_Send(messnex);

    if(source==1)
    {
        sprintf(messnex,"page2.b%d.bco=65535",CurrentSound);
        Nextion_Send(messnex);
        sprintf(messnex,"page2.b%d.pco=0",CurrentSound);
        Nextion_Send(messnex);
    }

    // Write the sound number in a file (only a sound that was read)
    if(loaded)
    {
        sprintf(path,"/sound/last.lst");
        file = SD_MMC.open(path,"wb");
        wr=file.write((uint8_t*)&snd,1);
        file.close();
    }
   
       
}


/***************************************************/
/*                                                 */
/*                                                 */
/*                                                 */
/***************************************************/
void SDCard_LoadLastSound()
{
    char path[30];
    uint8_t snd=0;

    // Read the sound number in a file
    sprintf(path,"/sound/last.lst");
    File file = SD_MMC.open(path,"rb");
    if(file)
    {
        if(file.read((uint8_t*)&snd,1)!=1)
            snd=0;
        file.close();
    }
    if(snd>=SDCARD_NAX_NAME)
        snd=0;

    SDCard_LoadSound(snd,1);
}

/***************************************************/
/*                                                 */
/*                                                 */
/*                                                 */
/***************************************************/
void SDCard_SaveMidiRx()
{
    char path[30];
    uint16_t wr;
    // Write the Midirx in a file

    MidiRx = fstoval(WSMidiRx,1,16,127);

    sprintf(path,"/System/midirx.cfg");
    File file = SD_MMC.open(path,"wb+");
    wr=file.write((uint8_t*)&MidiRx,1);
    wr=file.write((uint8_t*)&MidiMode,1);
    wr=file.write((uint8_t*)&MidiRelCC,1);
    wr=file.write((uint8_t*)&MidiRelMin,1);        
    wr=file.write((uint8_t*)&MidiRelMax,1);
    wr=file.write((uint8_t*)&IntAudioIn,1);
    

    Serial.printf("Save file midirx.cfg\n");

    /*
    Serial.printf("Midi Rx is      %d\n",MidiRx);
    Serial.printf("Midi Mode is    %d\n",MidiMode);
    Serial.printf("Midi Rel CC is  %d\n",MidiRelCC);
    Serial.printf("Midi Rel Min is %d\n",MidiRelMin);
    Serial.printf("Midi Rel Max is %d\n",MidiRelMax);
    Serial.printf("Audio In is     %d\n",IntAudioIn);
    */

    file.close();   
}

/***************************************************/
/*                                                 */
/*                                                 */
/*                                                 */
/***************************************************/
void SDCard_LoadMidiRx()
{
int val;   
int valrd;

    char path[30];
    uint16_t rd;
    // Read the Midirx in a file
    sprintf(path,"/System/midirx.cfg");
    File file = SD_MMC.open(path,"rb");
    rd=file.read((uint8_t*)&MidiRx,1);
    rd=file.read((uint8_t*)&MidiMode,1);
    rd=file.read((uint8_t*)&MidiRelCC,1);
    rd=file.read((uint8_t*)&MidiRelMin,1);        
    rd=file.read((uint8_t*)&MidiRelMax,1);

    rd=file.read((uint8_t*)&IntAudioIn,1);

    WSMidiRx = valtofs(MidiRx,1,16,127);

    Serial.printf("Load file midirx.cfg\n");
    Fct_Ch_AudioIn(IntAudioIn);

    float temp;
    temp=((float)MidiMode/127)*MIDI_MODE_MAX;
    RealMidiMode=temp;    

   file.close();   
}

/***************************************************/
/*                                                 */
/*                                                 */
/*                                                 */
/***************************************************/
void SDCard_LoadBackDelay()
{
    char path[30];
    uint16_t rd;
    // Read the Midirx in a file
    sprintf(path,"/System/BackDelay.cfg");
    File file = SD_MMC.open(path,"rb");
    if(file)
    {
        rd=file.read((uint8_t*)&BackDelay,1);
        file.close();   
    }
    else
    {
        BackDelay=10;
    }
}




/***************************************************/
/*                                                 */
/*                                                 */
/*                                                 */
/***************************************************/
void SDCard_ReadSndName(uint8_t s)
{
uint8_t* ptname;

    memset(SndName,0,SDCARD_NAME_SIZE);
    if(s>=SDCARD_NAX_NAME)
    {
        // No name slot (the init sound is number 200)
        memset(SndName,' ',SDCARD_NAME_LEN);
        return;
    }
    ptname = tabname+s*SDCARD_NAME_SIZE;
    memcpy(SndName,ptname,SDCARD_NAME_LEN);
}

/***************************************************/
/*                                                 */
/*                                                 */
/*                                                 */
/***************************************************/
void SDCard_WriteSndName(uint8_t s)
{
uint8_t* ptname;

    if(s>=SDCARD_NAX_NAME)
        return;
    // Store the name as a clean record (SndName can hold old chars after its NUL)
    ptname = tabname+s*SDCARD_NAME_SIZE;
    SDCard_SetNameRecord(ptname,SndName,SDCARD_NAME_SIZE);
    SDCard_ReadSndName(s);
    Serial.printf("New Name %s\r\n",SndName);

}

/***************************************************/
/*                                                 */
/*                                                 */
/*                                                 */
/***************************************************/
void SDCard_LoadSndName()
{
char path[30];
size_t size;
size_t rd=0;
uint16_t start,n,j;

    // 38 37 36 35 34 33 32 31 0D 0A -> 87654321 + CR + LF
    // Names start blank: a name not found in the file stays blank
    NamesLoadOk = 0;
    SDCard_ClearSndName();

    sprintf(path,"/sound/Names.txt");
    File file = SD_MMC.open(path,"rb");
    if(!file)
    {
        // No file yet: the first rename creates it
        Serial.printf("No %s, names are blank\n",path);
        NamesLoadOk = 1;
        return;
    }

    // Read the whole file
    size = file.size();
    if(size>SDCARD_NAME_FILE_MAX)
        size=SDCARD_NAME_FILE_MAX;
    if(size>0)
        rd=file.read(NameFileBuf,size);
    file.close();
    if(rd!=size)
    {
        // Keep blank names, and never write them back over the file
        Serial.printf("Load %s FAILED: read %d of %d bytes, names not saved until reboot\n",path,(int)rd,(int)size);
        return;
    }

    if(size==SDCARD_TAB_NAME)
    {
        // File written by the synth: fixed records of SDCARD_NAME_SIZE bytes
        for(n=0;n<SDCARD_NAX_NAME;n++)
            SDCard_SetNameRecord(tabname+n*SDCARD_NAME_SIZE,NameFileBuf+n*SDCARD_NAME_SIZE,SDCARD_NAME_LEN);
    }
    else
    {
        // File edited on a computer: one name per line
        start=0;
        n=0;
        for(j=0;j<=size && n<SDCARD_NAX_NAME;j++)
        {
            if(j==size || NameFileBuf[j]==0x0A)
            {
                if(j>start || j<size)
                    SDCard_SetNameRecord(tabname+(n++)*SDCARD_NAME_SIZE,NameFileBuf+start,j-start);
                start=j+1;
            }
        }
    }
    NamesLoadOk = 1;

    for(n=0;n<20;n++)
    {
        SDCard_ReadSndName(n);
        Serial.printf("File Name %03d %s\n",n,SndName);
    }
}

/***************************************************/
/*                                                 */
/*                                                 */
/*                                                 */
/***************************************************/
void SDCard_SaveSndName()
{
char path[30];
size_t wr;

    // 38 37 36 35 34 33 32 31 0D 0A -> 87654321 + CR + LF
    if(!NamesLoadOk)
    {
        // The names in memory did not come from the file: keep the file as it is
        Serial.printf("Names.txt NOT saved: names were not loaded from the card\n");
        return;
    }

    sprintf(path,"/sound/Names.txt");
    File file = SD_MMC.open(path,"wb");
    if(!file)
    {
        Serial.printf("Save %s FAILED: cannot open\n",path);
        return;
    }
    memcpy(NameFileBuf,tabname,SDCARD_TAB_NAME);
    wr=file.write(NameFileBuf,SDCARD_TAB_NAME);
    file.close();
    if(wr!=SDCARD_TAB_NAME)
        Serial.printf("Save %s FAILED: wrote %d of %d bytes\n",path,(int)wr,SDCARD_TAB_NAME);
}

/***************************************************/
/*                                                 */
/*                                                 */
/*                                                 */
/***************************************************/
void SDCard_Display10SndName()
{
    for(uint8_t i=0;i<10;i++)
    {
        SDCard_ReadSndName(i+SoundNameInc10*10);
        sprintf(messnex,"page2.b%d.txt=%c%s%c",i,0x22,SndName,0x22);
        Nextion_Send(messnex);
        Serial.printf("%s\n",SndName);
    }
}

/***************************************************/
/* bk bank                                         */
/* wa wavefrom                                     */
/*                                                 */
/***************************************************/
void SDCard_LoadWave(uint8_t bk,uint8_t wa)
{
char path[30];
size_t rd=0;
uint16_t j;
uint8_t tabspl[WAVEFORM_CNT*2];
int16_t tmp16;
uint8_t *pt;

    Serial.printf("Load wave bk %d wa %d\n",bk,wa);
    pt = &tabspl[0];
    sprintf(path,"/AKWF/%03d/%03d.raw",bk,wa);
    File file = SD_MMC.open(path,"rb");
    if(file)
    {
        rd=file.read(pt,WAVEFORM_CNT*2);
        file.close();
    }
    Serial.printf("File read %s data %d\n",path,(int)rd);
    if(rd!=WAVEFORM_CNT*2)
    {
        // Keep the previous waveform rather than play uninitialised memory
        Serial.printf("Load wave FAILED\n");
        return;
    }
    j=0;
    for (int i = 0; i < WAVEFORM_CNT; i++)
    {
        tmp16 = tabspl[j+1]<<8;
        tmp16 +=tabspl[j];
        waveAKWF[i] = (float)(tmp16)/32768.0f;
        j+=2;
    }
}




