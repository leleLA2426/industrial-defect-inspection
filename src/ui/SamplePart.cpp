#include "SamplePart.h"
#include <opencv2/imgproc.hpp>
#include <cmath>
#include <algorithm>

namespace {
// 用径向亮度模拟金属车纹，以角度控制镜面反光。固定随机种子便于重复验证。
cv::Mat renderPart()
{
    cv::Mat image(768,1152,CV_8UC3);
    cv::RNG noise(2026);
    for (int y=0;y<image.rows;++y) {
        auto* row = image.ptr<cv::Vec3b>(y);
        for (int x=0;x<image.cols;++x) {
            const double u=x-576, v=y-384;
            const double r=std::hypot(u,v), a=std::atan2(v,u);
            const double grain=noise.gaussian(3.5);
            const double shine=std::cos(4*a+1.4)+0.28*std::sin(7*a);
            double l=44-0.027*r+4*std::sin(y*1.71)+2*std::sin(y*0.33);
            if (r<375) l*=0.48+0.5*std::max(0.,r-346)/29;
            if (r<=348 && r>=129) {
                l=181+48*shine+7*std::sin(3*r)+3*std::sin(11*r);
                if (r>342 || r<136) l=133+105*std::cos(a+1.1);
                if (r>345 || r<131) l=50;
                if ((r>283 && r<292) || (r>181 && r<190)) l=125-94*std::cos(a+1.1);
                if (r>=190 && r<=283) {
                    const double d=r-236;
                    l=31+0.03*d*d+14*shine;
                    const double t=std::remainder(a,2*CV_PI/14);
                    const double dx=u-236*std::cos(a-t), dy=v-236*std::sin(a-t);
                    const double b=std::hypot(dx,dy);
                    if (b>48 && std::abs(d)<23) l=90+40*shine+1.7*d;
                    if (b<48) l=14;
                    if (b<43) {
                        const double z=std::sqrt(43*43-b*b);
                        const double dot=(z*0.74-dx*0.36-dy*0.56)/43;
                        l=36+140*std::max(0.,dot)+130*std::pow(std::max(0.,dot),14)
                            +77*std::pow(b/43,5)+33*std::cos((dy-0.4*dx)/8);
                    }
                }
                for (int radius : {143,174,299,336}) {
                    if (std::abs(r-radius)<1) l*=0.51;
                    if (std::abs(r-radius-2)<1) l+=35;
                }
            }
            l+=grain;
            row[x]=cv::Vec3b(cv::saturate_cast<uchar>(l+13),cv::saturate_cast<uchar>(l+5),
                             cv::saturate_cast<uchar>(l));
        }
    }
    return image;
}
}

cv::Mat samplePart(bool scratched)
{
    static const auto clean=renderPart();
    static const auto defect=[]{
        auto copy=clean.clone();
        const std::vector<cv::Point> crack{{848,235},{866,255},{864,269},{873,277},{876,295},{893,318}};
        cv::polylines(copy,crack,false,{238,243,249},8,cv::LINE_AA);
        cv::polylines(copy,crack,false,{17,16,15},6,cv::LINE_AA);
        cv::line(copy,{875,291},{864,306},{19,17,14},2,cv::LINE_AA);
        return copy;
    }();
    return scratched ? defect : clean;
}
