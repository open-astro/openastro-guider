/*
 *  usImage.h
 *  PHD Guiding
 *
 *  Created by Craig Stark on 9/20/08.
 *  Copyright (c) 2006-2009 Craig Stark.
 *  All rights reserved.
 *
 *  This source code is distributed under the following "BSD" license
 *  Redistribution and use in source and binary forms, with or without
 *  modification, are permitted provided that the following conditions are met:
 *    Redistributions of source code must retain the above copyright notice,
 *     this list of conditions and the following disclaimer.
 *    Redistributions in binary form must reproduce the above copyright notice,
 *     this list of conditions and the following disclaimer in the
 *     documentation and/or other materials provided with the distribution.
 *    Neither the name of Craig Stark, Stark Labs nor the names of its
 *     contributors may be used to endorse or promote products derived from
 *     this software without specific prior written permission.
 *
 *  THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
 *  AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 *  IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 *  ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE
 *  LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 *  CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 *  SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 *  INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 *  CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 *  ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 *  POSSIBILITY OF SUCH DAMAGE.
 *
 */

#ifndef USIMAGECLASS
#define USIMAGECLASS

class usImage
{
public:
    unsigned short *ImageData; // Pointer to raw data
    unsigned short *BeforeDark; // ImageData as captured, before a dark was subtracted; null if none was
    wxSize Size; // Dimensions of image
    wxRect Subframe; // where the valid data is
    wxRect LimitFrame; // associated frame limit, empty rect when no frame limit
    unsigned int NPixels;
    unsigned short MinADU;
    unsigned short MaxADU;
    unsigned short MedianADU;
    unsigned short FiltMin;
    unsigned short FiltMax;
    wxDateTime ImgStartTime;
    int ImgExpDur; // milli-seconds
    int ImgStackCnt;
    wxByte Binning;
    wxByte BitsPerPixel;
    unsigned int Gain;
    unsigned short Pedestal;
    unsigned int FrameNum;
    // #259: never reset, unlike FrameNum, which restarts at every capture and guiding start;
    // each usImage gets the next one, so the HTTP /api/frame.jpg ETag changes with the image
    const unsigned int ImageId;

    usImage()
        : ImageData(nullptr), BeforeDark(nullptr), NPixels(0), MinADU(0), MaxADU(0), MedianADU(0), FiltMin(0), FiltMax(0),
          ImgExpDur(0), ImgStackCnt(1), Binning(0), BitsPerPixel(0), Gain(0), Pedestal(0), FrameNum(0), ImageId(NextImageId())
    {
    }
    ~usImage()
    {
        delete[] ImageData;
        delete[] BeforeDark;
    }

    bool Init(const wxSize& size);
    bool Init(int width, int height) { return Init(wxSize(width, height)); }
    void SwapImageData(usImage& other);
    void KeepBeforeDark();
    void CalcStats();
    void InitImgStartTime();
    bool CopyFrom(const usImage& src);
    bool Load(const wxString& fname);
    bool Save(const wxString& fname, const wxString& hdrComment = wxEmptyString) const;
    unsigned short& Pixel(int x, int y) { return ImageData[y * Size.x + x]; }
    const unsigned short& Pixel(int x, int y) const { return ImageData[y * Size.x + x]; }
    void Clear(void);

private:
    static unsigned int NextImageId();
};

inline void usImage::Clear(void)
{
    memset(ImageData, 0, NPixels * sizeof(unsigned short));
}

#endif
