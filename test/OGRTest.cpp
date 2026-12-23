#include "Box.h"
#include "CoordinateTransformation.h"
#include "OGR.h"
#include "Shape.h"
#include "Shape_circle.h"
#include "Shape_rect.h"
#include "Shape_sphere.h"
#include "SpatialReference.h"
#include <fmt/format.h>
#include <geos/geom/CoordinateSequence.h>
#include <geos/geom/GeometryFactory.h>
#include <geos/geom/LineString.h>
#include <geos/geom/LinearRing.h>
#include <geos/geom/Polygon.h>
#include <geos/geom/util/PolygonExtracter.h>
#include <geos/io/WKBReader.h>
#include <geos/operation/overlayng/OverlayNG.h>
#include <geos/util/TopologyException.h>
#include <macgyver/StaticCleanup.h>
#include <regression/tframe.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <ogr_geometry.h>
#include <optional>
#include <random>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace std;

const int precision = 2;

namespace Tests
{
// ----------------------------------------------------------------------

void exportToWkt_spatialreference()
{
  std::unique_ptr<OGRSpatialReference> srs(new OGRSpatialReference);
  OGRErr err = srs->SetFromUserInput("WGS84");
  if (err != OGRERR_NONE)
    TEST_FAILED("Failed to create spatial reference WGS84");

  std::string result = Fmi::OGR::exportToWkt(*srs);

  if (result.substr(0, 15) != "GEOGCS[\"WGS 84\"")
    TEST_FAILED("Failed to export WGS84 spatial reference as WKT");

  TEST_PASSED();
}

// ----------------------------------------------------------------------

void exportToProj()
{
  {
    std::unique_ptr<OGRSpatialReference> srs(new OGRSpatialReference);
    OGRErr err = srs->SetFromUserInput("WGS84");
    if (err != OGRERR_NONE)
      TEST_FAILED("Failed to create spatial reference WGS84");

    std::string result = Fmi::OGR::exportToProj(*srs);

    if (result != "+proj=longlat +datum=WGS84 +no_defs")
      TEST_FAILED("Failed to export WGS84 spatial reference as PROJ, got '" + result + "'");
  }

  {
    std::unique_ptr<OGRSpatialReference> srs(new OGRSpatialReference);
    OGRErr err = srs->SetFromUserInput("+proj=latlong +datum=WGS84");
    if (err != OGRERR_NONE)
      TEST_FAILED("Failed to create spatial reference +proj=latlong +datum=WGS84");

    std::string result = Fmi::OGR::exportToProj(*srs);

    if (result != "+proj=longlat +datum=WGS84 +no_defs")
      TEST_FAILED("Failed to export +proj=latlong +datum=WGS84 spatial reference as PROJ, got '" +
                  result + "'");
  }

  {
    std::unique_ptr<OGRSpatialReference> srs(new OGRSpatialReference);
    OGRErr err = srs->SetFromUserInput("EPSG:4326");
    if (err != OGRERR_NONE)
      TEST_FAILED("Failed to create spatial reference +init=epsg:4326");

    std::string result = Fmi::OGR::exportToProj(*srs);

    // Result seems to depend on PROJ.4 version
    if (result != "+proj=longlat +datum=WGS84 +no_defs" &&
        result != "+proj=longlat +ellps=WGS84 +towgs84=0,0,0,0,0,0,0 +no_defs")
      TEST_FAILED("Failed to export +init=epsg:4326 spatial reference as PROJ, got '" + result +
                  "'");
  }

  {
    std::unique_ptr<OGRSpatialReference> srs(new OGRSpatialReference);
    OGRErr err = srs->SetFromUserInput("EPSG:4326");
    if (err != OGRERR_NONE)
      TEST_FAILED("Failed to create spatial reference EPSG:4326");

    std::string result = Fmi::OGR::exportToProj(*srs);

    // Second construction
    err = srs->SetFromUserInput(result.c_str());
    if (err != OGRERR_NONE)
      TEST_FAILED("Failed to create secondary spatial reference from EPSG:4326");

    result = Fmi::OGR::exportToProj(*srs);

    if (result != "+proj=longlat +datum=WGS84 +no_defs")
      TEST_FAILED("Failed to export +init=epsg:4326 spatial reference as PROJ, got '" + result +
                  "'");
  }

  {
    std::unique_ptr<OGRSpatialReference> srs(new OGRSpatialReference);
    OGRErr err = srs->SetFromUserInput("EPSG:2393");
    if (err != OGRERR_NONE)
      TEST_FAILED("Failed to create spatial reference EPSG:2393");

    std::set<std::string> expected = {
        // GEOS-3.11, proj-9.0
        "+proj=tmerc +lat_0=0 +lon_0=27 +k=1 +x_0=3500000 +y_0=0 +ellps=intl "
        "+towgs84=-96.062,-82.428,-121.753,4.801,0.345,-1.376,1.496 +units=m +no_defs",

        // GEOS-3.12, proj-9.2
        "+proj=tmerc +lat_0=0 +lon_0=27 +k=1 +x_0=3500000 +y_0=0 +ellps=intl +units=m +no_defs"};
    std::string result = Fmi::OGR::exportToProj(*srs);

    if (expected.count(result) == 0)
      TEST_FAILED("Failed to export EPSG:2393 spatial reference as PROJ, got '" + result + "'");
  }

  TEST_PASSED();
}

// ----------------------------------------------------------------------

void expand_geometry()
{
  // point Helsinki
  const char* point = "POINT (24.9459 60.1921)";
  const char* linestring = "LINESTRING (24.9459 60.1921, 24.9859 60.2921)";

  OGRGeometry* input_geom;
  OGRGeometry* output_geom;

  OGRSpatialReference srs;
  srs.importFromEPSGA(4326);

  const auto box = Fmi::Box::identity();  // identity transformation
  int precision = 6;

  OGRGeometryFactory::createFromWkt(point, &srs, &input_geom);
  // circle around helsinki coordinates  with 1 km radius
  output_geom = Fmi::OGR::expandGeometry(input_geom, 1000);

  std::string result = Fmi::OGR::exportToSvg(*output_geom, box, precision);
  // OGRGeometryFactory::destroyGeometry(output_geom); needed in the next test
  OGRGeometryFactory::destroyGeometry(input_geom);

  std::string ok =
      "M24.963866 60.1921 24.963811 60.191398 24.963645 60.190701 24.96337 60.190012 24.962987 "
      "60.189335 24.962499 60.188676 24.961908 60.188038 24.961219 60.187425 24.960435 60.186841 "
      "24.959562 60.18629 24.958604 60.185774 24.957568 60.185297 24.95646 60.184862 24.955287 "
      "60.184472 24.954057 60.184128 24.952775 60.183834 24.951452 60.183591 24.950094 60.1834 "
      "24.948711 60.183263 24.94731 60.183181 24.9459 60.183153 24.94449 60.183181 24.943089 "
      "60.183263 24.941706 60.1834 24.940348 60.183591 24.939025 60.183834 24.937743 60.184128 "
      "24.936513 60.184472 24.93534 60.184862 24.934232 60.185297 24.933196 60.185774 24.932238 "
      "60.18629 24.931365 60.186841 24.930581 60.187425 24.929892 60.188038 24.929301 60.188676 "
      "24.928813 60.189335 24.92843 60.190012 24.928155 60.190701 24.927989 60.191398 24.927934 "
      "60.1921 24.927989 60.192802 24.928155 60.193499 24.92843 60.194188 24.928813 60.194864 "
      "24.929301 60.195523 24.929892 60.196161 24.930581 60.196774 24.931365 60.197358 24.932238 "
      "60.197909 24.933196 60.198425 24.934232 60.198902 24.93534 60.199337 24.936513 60.199727 "
      "24.937743 60.20007 24.939025 60.200364 24.940348 60.200607 24.941706 60.200797 24.943089 "
      "60.200934 24.94449 60.201017 24.9459 60.201045 24.94731 60.201017 24.948711 60.200934 "
      "24.950094 60.200797 24.951452 60.200607 24.952775 60.200364 24.954057 60.20007 24.955287 "
      "60.199727 24.95646 60.199337 24.957568 60.198902 24.958604 60.198425 24.959562 60.197909 "
      "24.960435 60.197358 24.961219 60.196774 24.961908 60.196161 24.962499 60.195523 24.962987 "
      "60.194864 24.96337 60.194188 24.963645 60.193499 24.963811 60.192802Z";

  if (result != ok)
    TEST_FAILED("Expected: " + ok + "\n\tObtained: " + result);

  // expand circle another 1 km
  OGRGeometry* output_geom2 = Fmi::OGR::expandGeometry(output_geom, 1000);

  result = Fmi::OGR::exportToSvg(*output_geom2, box, precision);
  OGRGeometryFactory::destroyGeometry(output_geom);
  OGRGeometryFactory::destroyGeometry(output_geom2);

  ok = "M24.981819 60.192451 24.981819 60.191749 24.981763 60.191047 24.981653 60.190347 24.981487 "
       "60.189649 24.981266 60.188955 24.980991 60.188266 24.980662 60.187583 24.980279 60.186907 "
       "24.979843 60.186239 24.979355 60.18558 24.978815 60.184931 24.978224 60.184293 24.977584 "
       "60.183666 24.976894 60.183053 24.976157 60.182454 24.975373 60.18187 24.974544 60.181302 "
       "24.973671 60.18075 24.972755 60.180216 24.971797 60.1797 24.9708 60.179203 24.969764 "
       "60.178726 24.968691 60.178269 24.967583 60.177834 24.966442 60.177421 24.965269 60.177031 "
       "24.964066 60.176664 24.962835 60.17632 24.961578 60.176001 24.960297 60.175707 24.958994 "
       "60.175438 24.95767 60.175195 24.956329 60.174978 24.954971 60.174787 24.953599 60.174623 "
       "24.952216 60.174486 24.950822 60.174376 24.949421 60.174293 24.948015 60.174238 24.946605 "
       "60.17421 24.945195 60.17421 24.943785 60.174238 24.942379 60.174293 24.940978 60.174376 "
       "24.939584 60.174486 24.938201 60.174623 24.936829 60.174787 24.935471 60.174978 24.93413 "
       "60.175195 24.932806 60.175438 24.931503 60.175707 24.930222 60.176001 24.928965 60.17632 "
       "24.927734 60.176664 24.926531 60.177031 24.925358 60.177421 24.924217 60.177834 24.923109 "
       "60.178269 24.922036 60.178726 24.921 60.179203 24.920003 60.1797 24.919045 60.180216 "
       "24.918129 60.18075 24.917256 60.181302 24.916427 60.18187 24.915643 60.182454 24.914906 "
       "60.183053 24.914216 60.183666 24.913576 60.184293 24.912985 60.184931 24.912445 60.18558 "
       "24.911957 60.186239 24.911521 60.186907 24.911138 60.187583 24.910809 60.188266 24.910534 "
       "60.188955 24.910313 60.189649 24.910147 60.190347 24.910037 60.191047 24.909981 60.191749 "
       "24.909981 60.192451 24.910037 60.193153 24.910147 60.193853 24.910313 60.194551 24.910534 "
       "60.195245 24.910809 60.195933 24.911138 60.196616 24.911521 60.197292 24.911957 60.19796 "
       "24.912445 60.198619 24.912985 60.199268 24.913576 60.199906 24.914216 60.200531 24.914906 "
       "60.201144 24.915643 60.201743 24.916427 60.202327 24.917256 60.202895 24.918129 60.203446 "
       "24.919045 60.20398 24.920003 60.204496 24.921 60.204992 24.922036 60.205469 24.923109 "
       "60.205925 24.924217 60.206359 24.925358 60.206772 24.926531 60.207162 24.927734 60.207529 "
       "24.928965 60.207872 24.930222 60.208191 24.931503 60.208485 24.932806 60.208753 24.93413 "
       "60.208996 24.935471 60.209213 24.936829 60.209404 24.938201 60.209568 24.939584 60.209705 "
       "24.940978 60.209815 24.942379 60.209897 24.943785 60.209952 24.945195 60.20998 24.946605 "
       "60.20998 24.948015 60.209952 24.949421 60.209897 24.950822 60.209815 24.952216 60.209705 "
       "24.953599 60.209568 24.954971 60.209404 24.956329 60.209213 24.95767 60.208996 24.958994 "
       "60.208753 24.960297 60.208485 24.961578 60.208191 24.962835 60.207872 24.964066 60.207529 "
       "24.965269 60.207162 24.966442 60.206772 24.967583 60.206359 24.968691 60.205925 24.969764 "
       "60.205469 24.9708 60.204992 24.971797 60.204496 24.972755 60.20398 24.973671 60.203446 "
       "24.974544 60.202895 24.975373 60.202327 24.976157 60.201743 24.976894 60.201144 24.977584 "
       "60.200531 24.978224 60.199906 24.978815 60.199268 24.979355 60.198619 24.979843 60.19796 "
       "24.980279 60.197292 24.980662 60.196616 24.980991 60.195933 24.981266 60.195245 24.981487 "
       "60.194551 24.981653 60.193853 24.981763 60.193153Z";

  if (result != ok)
    TEST_FAILED("Expected: " + ok + "\n\tObtained: " + result);

  OGRGeometryFactory::createFromWkt(&linestring, &srs, &input_geom);

  // expand line by 1 km
  output_geom = Fmi::OGR::expandGeometry(input_geom, 1000);

  result = Fmi::OGR::exportToSvg(*output_geom, box, precision);

  OGRGeometryFactory::destroyGeometry(output_geom);
  OGRGeometryFactory::destroyGeometry(input_geom);

  ok = "M24.977089 60.29297 24.977254 60.29331 24.977472 60.293643 24.977742 60.293967 24.978062 "
       "60.294279 24.978431 60.294577 24.978845 60.29486 24.979303 60.295127 24.979802 60.295374 "
       "24.980338 60.295602 24.980909 60.295807 24.98151 60.29599 24.982139 60.296149 24.98279 "
       "60.296283 24.983461 60.296391 24.984147 60.296473 24.984844 60.296528 24.985547 60.296555 "
       "24.986252 60.296555 24.986955 60.296528 24.987652 60.296473 24.988338 60.296392 24.989009 "
       "60.296283 24.989661 60.296149 24.990289 60.295991 24.99089 60.295808 24.991461 60.295602 "
       "24.991997 60.295374 24.992496 60.295127 24.992954 60.294861 24.993369 60.294577 24.993738 "
       "60.294279 24.994058 60.293967 24.994328 60.293644 24.994546 60.293311 24.99471 60.29297 "
       "24.994821 60.292624 24.994876 60.292275 24.994876 60.291925 24.994821 60.291576 24.994711 "
       "60.29123 24.954711 60.191228 24.954546 60.190886 24.954328 60.190552 24.954058 60.190228 "
       "24.953738 60.189915 24.953369 60.189615 24.952955 60.189331 24.952497 60.189064 24.951998 "
       "60.188815 24.951462 60.188587 24.950891 60.188381 24.95029 60.188197 24.949661 60.188038 "
       "24.94901 60.187903 24.948339 60.187795 24.947653 60.187713 24.946956 60.187658 24.946253 "
       "60.18763 24.945548 60.18763 24.944845 60.187658 24.944148 60.187713 24.943462 60.187795 "
       "24.942791 60.187903 24.942139 60.188038 24.941511 60.188197 24.94091 60.188381 24.940339 "
       "60.188587 24.939803 60.188815 24.939304 60.189063 24.938846 60.189331 24.938431 60.189615 "
       "24.938062 60.189914 24.937742 60.190227 24.937472 60.190552 24.937254 60.190886 24.93709 "
       "60.191227 24.936979 60.191574 24.936924 60.191924 24.936924 60.192275 24.936979 60.192626 "
       "24.937089 60.192972Z";

  if (result != ok)
    TEST_FAILED("Expected: " + ok + "\n\tObtained: " + result);

  TEST_PASSED();
}

// ----------------------------------------------------------------------

void expand_geometry_radius_limits()
{
  OGRSpatialReference srs;
  srs.importFromEPSGA(4326);

  for (const char* wkt : {"POINT (24.9459 60.1921)",
                          "LINESTRING (24.9459 60.1921, 24.9859 60.2921)",
                          "MULTILINESTRING ((24 60, 25 60), (24 61, 25 61))"})
  {
    OGRGeometry* input_geom = nullptr;
    OGRGeometryFactory::createFromWkt(wkt, &srs, &input_geom);
    std::unique_ptr<OGRGeometry> input(input_geom);

    // A radius which rounded to zero metres used to give an empty buffer and a null ring
    for (double radius : {0.0001, 0.3, 0.6})
    {
      std::unique_ptr<OGRGeometry> output(Fmi::OGR::expandGeometry(input.get(), radius));
      if (!output)
        TEST_FAILED(fmt::format("Expected a geometry for {} with radius {}", wkt, radius));
    }

    for (double radius : {1e22, 9.2233699999999999e+21, 3e7, std::nan(""), HUGE_VAL})
    {
      bool thrown = false;
      try
      {
        std::unique_ptr<OGRGeometry> output(Fmi::OGR::expandGeometry(input.get(), radius));
      }
      catch (...)
      {
        thrown = true;
      }
      if (!thrown)
        TEST_FAILED(fmt::format("Expected an exception for {} with radius {}", wkt, radius));
    }
  }

  TEST_PASSED();
}

// ----------------------------------------------------------------------

void exportToSvg_wiki_examples()
{
  using Fmi::Box;
  using Fmi::OGR::exportToSvg;

  // Ref: http://en.wikipedia.org/wiki/Well-known_text

  const char* point = "POINT (30 10)";
  const char* linestring = "LINESTRING (30 10, 10 30, 40 40)";
  const char* polygon1 = "POLYGON ((30 10, 40 40, 20 40, 10 20, 30 10))";
  const char* polygon2 =
      "POLYGON ((35 10, 45 45, 15 40, 10 20, 35 10),(20 30, 35 35, 30 20, 20 30))";
  const char* multipoint1 = "MULTIPOINT ((10 40), (40 30), (20 20), (30 10))";
  const char* multipoint2 = "MULTIPOINT (10 40, 40 30, 20 20, 30 10)";
  const char* multilinestring =
      "MULTILINESTRING ((10 10, 20 20, 10 40),(40 40, 30 30, 40 20, 30 10))";
  const char* multipolygon1 =
      "MULTIPOLYGON (((30 20, 45 40, 10 40, 30 20)),((15 5, 40 10, 10 20, 5 10, 15 5)))";
  const char* multipolygon2 =
      "MULTIPOLYGON (((40 40, 20 45, 45 30, 40 40)),((20 35, 10 30, 10 10, 30 5, 45 20, 20 35),(30 "
      "20, 20 15, 20 25, 30 20)))";

  Box box = Box::identity();  // identity transformation

  OGRGeometry* geom;
  {
    OGRGeometryFactory::createFromWkt(point, NULL, &geom);
    string result = exportToSvg(*geom, box, precision);
    OGRGeometryFactory::destroyGeometry(geom);
    string ok = "M30 10";
    if (result != ok)
      TEST_FAILED("Expected: " + ok + "\n\tObtained: " + result);
  }

  {
    OGRGeometryFactory::createFromWkt(linestring, NULL, &geom);
    string result = exportToSvg(*geom, box, precision);
    OGRGeometryFactory::destroyGeometry(geom);
    string ok = "M30 10 10 30 40 40";
    if (result != ok)
      TEST_FAILED("Expected: " + ok + "\n\tObtained: " + result);
  }

  {
    OGRGeometryFactory::createFromWkt(polygon1, NULL, &geom);
    string result = exportToSvg(*geom, box, precision);
    OGRGeometryFactory::destroyGeometry(geom);
    string ok = "M30 10 40 40 20 40 10 20Z";
    if (result != ok)
      TEST_FAILED("Expected: " + ok + "\n\tObtained: " + result);
  }

  {
    OGRGeometryFactory::createFromWkt(polygon2, NULL, &geom);
    string result = exportToSvg(*geom, box, precision);
    OGRGeometryFactory::destroyGeometry(geom);
    string ok = "M35 10 45 45 15 40 10 20ZM20 30 35 35 30 20Z";
    if (result != ok)
      TEST_FAILED("Expected: " + ok + "\n\tObtained: " + result);
  }

  {
    OGRGeometryFactory::createFromWkt(multipoint1, NULL, &geom);
    string result = exportToSvg(*geom, box, precision);
    OGRGeometryFactory::destroyGeometry(geom);
    string ok = "M10 40M40 30M20 20M30 10";
    if (result != ok)
      TEST_FAILED("Expected: " + ok + "\n\tObtained: " + result);
  }

  {
    OGRGeometryFactory::createFromWkt(multipoint2, NULL, &geom);
    string result = exportToSvg(*geom, box, precision);
    OGRGeometryFactory::destroyGeometry(geom);
    string ok = "M10 40M40 30M20 20M30 10";
    if (result != ok)
      TEST_FAILED("Expected: " + ok + "\n\tObtained: " + result);
  }

  {
    OGRGeometryFactory::createFromWkt(multilinestring, NULL, &geom);
    string result = exportToSvg(*geom, box, precision);
    OGRGeometryFactory::destroyGeometry(geom);
    string ok = "M10 10 20 20 10 40M40 40 30 30 40 20 30 10";
    if (result != ok)
      TEST_FAILED("Expected: " + ok + "\n\tObtained: " + result);
  }

  {
    OGRGeometryFactory::createFromWkt(multipolygon1, NULL, &geom);
    string result = exportToSvg(*geom, box, precision);
    OGRGeometryFactory::destroyGeometry(geom);
    string ok = "M30 20 45 40 10 40ZM15 5 40 10 10 20 5 10Z";
    if (result != ok)
      TEST_FAILED("Expected: " + ok + "\n\tObtained: " + result);
  }

#if 0
	// Note: Using multipolygon2 twice will crash
	{
	  OGRGeometryFactory::createFromWkt(multipolygon2,NULL,&geom);
	  string result = exportToSvg(*geom, box, precision);
	  OGRGeometryFactory::destroyGeometry(geom);
	  string ok = "M40 40 20 45 45 30ZM20 35 10 30 10 10 30 5 45 20ZM30 20 20 15 20 25Z";
	  if(result != ok)
		TEST_FAILED("Expected: "+ok+"\n\tObtained: "+result);
	}
#endif

  // Finally test integer precision too
  {
    OGRGeometryFactory::createFromWkt(multipolygon2, NULL, &geom);
    string result = exportToSvg(*geom, box, 0);
    OGRGeometryFactory::destroyGeometry(geom);
    string ok = "M40 40 20 45 45 30ZM20 35 10 30 10 10 30 5 45 20ZM30 20 20 15 20 25Z";
    if (result != ok)
      TEST_FAILED("Expected: " + ok + "\n\tObtained: " + result);
  }

  TEST_PASSED();
}

// ----------------------------------------------------------------------

void exportToSvg_precision()
{
  using namespace Fmi;
  using Fmi::Box;
  using OGR::exportToSvg;

  // Create a new linestring with incremental coordinates

  OGRLineString* line = new OGRLineString;
  for (int i = -10; i < 100; i += 2)
  {
    double x = i / 100.0;
    double y = (i + 1) / 100.0;
    line->addPoint(x, y);
  }

  try
  {
    {
      string ok =
          "M-0.1 -0.09 -0.08 -0.07 -0.06 -0.05 -0.04 -0.03 -0.02 -0.01 0 0.01 0.02 0.03 0.04 0.05 "
          "0.06 0.07 0.08 0.09 0.1 0.11 0.12 0.13 0.14 0.15 0.16 0.17 0.18 0.19 0.2 0.21 0.22 0.23 "
          "0.24 0.25 0.26 0.27 0.28 0.29 0.3 0.31 0.32 0.33 0.34 0.35 0.36 0.37 0.38 0.39 0.4 0.41 "
          "0.42 0.43 0.44 0.45 0.46 0.47 0.48 0.49 0.5 0.51 0.52 0.53 0.54 0.55 0.56 0.57 0.58 "
          "0.59 0.6 0.61 0.62 0.63 0.64 0.65 0.66 0.67 0.68 0.69 0.7 0.71 0.72 0.73 0.74 0.75 0.76 "
          "0.77 0.78 0.79 0.8 0.81 0.82 0.83 0.84 0.85 0.86 0.87 0.88 0.89 0.9 0.91 0.92 0.93 0.94 "
          "0.95 0.96 0.97 0.98 0.99";

      string result = exportToSvg(*line, Box::identity(), 2.0);
      if (result != ok)
        TEST_FAILED("Precision 2:\n\tExpected: " + ok + "\n\tObtained: " + result);
    }

    {
      string ok =
          "M-0.1 -0.1 0 0 0 0.1 0.1 0.1 0.1 0.2 0.2 0.2 0.2 0.3 0.3 0.3 0.3 0.4 0.4 0.4 0.4 0.5 "
          "0.5 0.5 0.5 0.6 0.6 0.6 0.6 0.7 0.7 0.7 0.7 0.8 0.8 0.8 0.8 0.9 0.9 0.9 0.9 1 1 1";
      string result = exportToSvg(*line, Box::identity(), 1.0);
      if (result != ok)
        TEST_FAILED("Precision 1:\n\tExpected: " + ok + "\n\tObtained: " + result);
    }

    {
      string ok = "M-0.2 0 0 0 0.2 0.2 0.4 0.4 0.6 0.6 0.8 0.8 1 1";
      string result = exportToSvg(*line, Box::identity(), 0.7);
      if (result != ok)
        TEST_FAILED("Precision 0.7:\n\tExpected: " + ok + "\n\tObtained: " + result);
    }

    {
      string ok = "M0 0 0.3 0.3 0.6 0.6 0.9 0.9";
      string result = exportToSvg(*line, Box::identity(), 0.5);
      if (result != ok)
        TEST_FAILED("Precision 0.5:\n\tExpected: " + ok + "\n\tObtained: " + result);
    }

    {
      string ok = "M0 0 0.8 0.8";
      string result = exportToSvg(*line, Box::identity(), 0.1);
      if (result != ok)
        TEST_FAILED("Precision 0.1:\n\tExpected: " + ok + "\n\tObtained: " + result);
    }
  }
  catch (...)
  {
    OGRGeometryFactory::destroyGeometry(line);
    throw;
  }

  OGRGeometryFactory::destroyGeometry(line);

  TEST_PASSED();
}

// ----------------------------------------------------------------------

void lineclip()
{
  using namespace Fmi;
  using Fmi::Box;
  using OGR::exportToWkt;

  Box box(0, 0, 10, 10, 10, 10);  // 0,0-->10,10 with irrelevant transformation sizes

  int ntests = 75;

  char* mytests[75][2] = {
      // inside
      {"LINESTRING (1 1,1 9,9 9,9 1)", "LINESTRING (1 1,1 9,9 9,9 1)"},
      // outside
      {"LINESTRING (-1 -9,-1 11,9 11)", "GEOMETRYCOLLECTION EMPTY"},
      // go in from left
      {"LINESTRING (-1 5,5 5,9 9)", "LINESTRING (0 5,5 5,9 9)"},
      // go out from right
      {"LINESTRING (5 5,8 5,12 5)", "LINESTRING (5 5,8 5,10 5)"},
      // go in and out
      {"LINESTRING (5 -1,5 5,1 2,-3 2,1 6)", "MULTILINESTRING ((5 0,5 5,1 2,0 2),(0 5,1 6))"},
      // go along left edge
      {"LINESTRING (0 3,0 5,0 7)", "GEOMETRYCOLLECTION EMPTY"},
      // go out from left edge
      {"LINESTRING (0 3,0 5,-1 7)", "GEOMETRYCOLLECTION EMPTY"},
      // go in from left edge
      {"LINESTRING (0 3,0 5,2 7)", "LINESTRING (0 5,2 7)"},
      // triangle corner at bottom left corner
      {"LINESTRING (2 1,0 0,1 2)", "LINESTRING (2 1,0 0,1 2)"},
      // go from in to edge and back in
      {"LINESTRING (3 3,0 3,0 5,2 7)", "MULTILINESTRING ((3 3,0 3),(0 5,2 7))"},
      // go from in to edge and then straight out
      {"LINESTRING (5 5,10 5,20 5)", "LINESTRING (5 5,10 5)"},
      // triangle corner at left edge
      {"LINESTRING (3 3,0 6,3 9)", "LINESTRING (3 3,0 6,3 9)"},

      // polygon completely inside
      {"POLYGON ((5 5,5 6,6 6,6 5,5 5))", "POLYGON ((5 5,6 5,6 6,5 6,5 5))"},
      // polygon completely outside
      {"POLYGON ((15 15,15 16,16 16,16 15,15 15))", "GEOMETRYCOLLECTION EMPTY"},
      // polygon surrounds the rectangle
      {"POLYGON ((-1 -1,-1 11,11 11,11 -1,-1 -1))", "GEOMETRYCOLLECTION EMPTY"},
      // polygon cuts the rectangle
      {"POLYGON ((-1 -1,-1 5,5 5,5 -1,-1 -1))", "LINESTRING (5 0,5 5,0 5)"},
      // polygon with hole cuts the rectangle
      {"POLYGON ((-2 -2,-2 5,5 5,5 -2,-2 -2), (3 3,4 2,4 4,3 3))",
       "GEOMETRYCOLLECTION (POLYGON ((3 3,4 2,4 4,3 3)),LINESTRING (5 0,5 5,0 5))"},
      // rectangle cuts both the polygon and the hole
      {"POLYGON ((-2 -2,-2 5,5 5,5 -2,-2 -2), (-1 -1,3 1,3 3,-1 -1))",
       "MULTILINESTRING ((5 0,5 5,0 5),(0 0,3 3,3 1,1 0))"},
      // Triangle at two corners and one edge
      {
          "POLYGON ((0 0,5 10,10 0,0 0))",
          "LINESTRING (10 0,5 10,0 0)",
      },
      // Same triangle with another starting point
      {"POLYGON ((5 10,0 0,10 0,5 10))", "LINESTRING (10 0,5 10,0 0)"},
      // Triangle intersection at corner and edge
      {"POLYGON ((-5 -5,5 5,5 -5,-5 -5))", "LINESTRING (5 0,5 5,0 0)"},
      // Triangle intersection at adjacent edges
      {"POLYGON ((-1 5,5 11,5 5,-1 5))", "MULTILINESTRING ((0 5,5 5,5 10),(4 10,0 6))"},
      // One triangle intersection and one inside edge
      {"POLYGON ((-5 5,5 10,5 5,-5 5))", "LINESTRING (0 5,5 5,5 10,0.0 7.5)"},
      // Triangle intersection at center and end of the same edge
      {"POLYGON ((-10 5,10 10,10 5,-10 5))", "MULTILINESTRING ((0 5,10 5),(10 10,0.0 7.5))"},
      // Two different edges clips
      {"POLYGON ((-5 5,15 15,15 5,-5 5))", "MULTILINESTRING ((0 5,10 5),(5 10,0.0 7.5))"},
      // Inside triangle with all corners at edges
      {"POLYGON ((0 5,5 10,10 5,0 5))", "POLYGON ((0 5,10 5,5 10,0 5))"},
      // Inside triangle whose base is one of the edges
      {"POLYGON ((0 0,5 5,10 0,0 0))", "LINESTRING (10 0,5 5,0 0)"},
      // Triangle touching two corners on the outside
      {"POLYGON ((-5 5,5 15,15 5,-5 5))", "LINESTRING (0 5,10 5)"},
      // Triangle with a diagonal and sharing two edges
      {"POLYGON ((0 0,10 10,10 0,0 0))", "LINESTRING (10 10,0 0)"},
      // Triangle exits edge at a corner
      {"POLYGON ((-5 0,5 10,5 0,-5 0))", "LINESTRING (5 0,5 10,0 5)"},
      // Triangle enters edge at a corner
      {"POLYGON ((-5 10,5 10,0 0,-5 10))", "LINESTRING (0 0,5 10)"},
      // Triangle enters and exits the same edge
      {"POLYGON ((-5 0,5 10,15 0,-5 0))", "LINESTRING (10 5,5 10,0 5)"},
      // Triangle enters at a corner and exits at another
      {"POLYGON ((-5 -5,15 15,15 -5,-5 -5))", "LINESTRING (10 10,0 0)"},
      // From outside to nearest edge etc
      {"POLYGON ((-5 -5,0 5,5 0,-5 -5))", "LINESTRING (5 0,0 5)"},
      // From outside to opposite edge etc
      {"POLYGON ((-10 5,10 5,0 -5,-10 5))", "LINESTRING (5 0,10 5,0 5)"},

      // Drew all combinations I could imagine on paper, and added the following.

      // All triangles fully inside, but some edges will be removed
      {"POLYGON ((0 0,0 10,10 10,0 0))", "LINESTRING (0 0,10 10)"},
      {"POLYGON ((0 5,0 10,10 10,0 5))", "LINESTRING (0 5,10 10)"},
      {"POLYGON ((0 10,10 10,5 0,0 10))", "LINESTRING (0 10,5 0,10 10)"},
      {"POLYGON ((0 10,10 10,5 5,0 10))", "LINESTRING (0 10,5 5,10 10)"},
      {"POLYGON ((0 10,5 10,0 5,0 10))", "LINESTRING (0 5,5 10)"},
      {"POLYGON ((0 10,10 5,0 5,0 10))", "LINESTRING (0 5,10 5,0 10)"},
      {"POLYGON ((0 10,10 0,0 5,0 10))", "LINESTRING (0 5,10 0,0 10)"},
      {"POLYGON ((0 10,5 0,0 5,0 10))", "LINESTRING (0 5,5 0,0 10)"},
      {"POLYGON ((0 10,5 5,0 5,0 10))", "LINESTRING (0 5,5 5,0 10)"},
      {"POLYGON ((0 10,7 7,3 3,0 10))", "POLYGON ((0 10,3 3,7 7,0 10))"},
      {"POLYGON ((0 10,5 5,5 0,0 10))", "POLYGON ((0 10,5 0,5 5,0 10))"},
      {"POLYGON ((0 10,10 5,5 0,0 10))", "POLYGON ((0 10,5 0,10 5,0 10))"},
      {"POLYGON ((2 5,5 7,7 5,2 5))", "POLYGON ((2 5,7 5,5 7,2 5))"},
      {"POLYGON ((2 5,5 10,7 5,2 5))", "POLYGON ((2 5,7 5,5 10,2 5))"},
      {"POLYGON ((0 5,5 10,5 5,0 5))", "POLYGON ((0 5,5 5,5 10,0 5))"},
      {"POLYGON ((0 5,5 10,10 5,0 5))", "POLYGON ((0 5,10 5,5 10,0 5))"},
      {"POLYGON ((0 5,5 7,10 5,0 5))", "POLYGON ((0 5,10 5,5 7,0 5))"},

      // No points inside, one intersection
      {"POLYGON ((-5 10,0 15,0 10,-5 10))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((-5 10,0 5,-5 0,-5 10))", "GEOMETRYCOLLECTION EMPTY"},
      // No points inside, two intersections
      {"POLYGON ((-5 5,0 10,0 0,-5 5))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((-5 5,0 10,0 5,-5 5))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((-5 5,0 7,0 3,-5 5))", "GEOMETRYCOLLECTION EMPTY"},
      // One point inside
      {
          "POLYGON ((5 5,-5 0,-5 10,5 5))",
          "LINESTRING (0.0 2.5,5 5,0.0 7.5)",
      },
      {"POLYGON ((5 0,-5 0,-5 10,5 0))", "LINESTRING (5 0,0 5)"},
      {"POLYGON((10 0,-10 0,-10 10,10 0))", "LINESTRING (10 0,0 5)"},
      {"POLYGON ((5 0,-5 5,-5 10,5 0))", "LINESTRING (0.0 2.5,5 0,0 5)"},
      {"POLYGON ((10 5,-10 0,-10 10,10 5))", "LINESTRING (0.0 2.5,10 5,0.0 7.5)"},
      {"POLYGON ((10 10,-10 0,-10 5,10 10))", "LINESTRING (0 5,10 10,0.0 7.5)"},
      {"POLYGON ((5 5,-5 -5,-5 15,5 5))", "LINESTRING (0 0,5 5,0 10)"},
      {"POLYGON ((10 5,-10 -5,-10 15,10 5))", "LINESTRING (0 0,10 5,0 10)"},
      {
          "POLYGON ((5 0,-5 0,-5 20,5 0))",
          "LINESTRING (5 0,0 10)",
      },
      {"POLYGON ((10 0,-10 0,-10 20,10 0))", "LINESTRING (10 0,0 10)"},
      {
          "POLYGON ((5 5,-10 5,0 15,5 5))",
          "LINESTRING (0 5,5 5,2.5 10.0)",
      },
      {"POLYGON ((5 5,-5 -5,0 15,5 5))", "LINESTRING (0 0,5 5,2.5 10.0)"},
      {
          "POLYGON ((5 5,-15 -20,-15 30,5 5))",
          "LINESTRING (1 0,5 5,1 10)",
      },
      // Two points inside
      {"POLYGON ((5 7,5 3,-5 5,5 7))", "LINESTRING (0 4,5 3,5 7,0 6)"},
      {"POLYGON ((5 7,5 3,-5 13,5 7))", "LINESTRING (0 8,5 3,5 7,0 10)"},
      {"POLYGON ((6 6,4 4,-4 14,6 6))", "LINESTRING (0 9,4 4,6 6,1 10)"},

      // Polygon with hole which surrounds the rectangle
      {"POLYGON ((-2 -2,-2 12,12 12,12 -2,-2 -2),(-1 -1,11 -1,11 11,-1 11,-1 -1))",
       "GEOMETRYCOLLECTION EMPTY"},
      // Polygon surrounding the rect, but with a hole inside the rect
      {"POLYGON ((-2 -2,-2 12,12 12,12 -2,-2 -2),(1 1,9 1,9 9,1 9,1 1))",
       "POLYGON ((1 1,9 1,9 9,1 9,1 1))"}

  };

  int errors = 0;
  for (int test = 0; test < ntests; ++test)
  {
    OGRGeometry* input;
    OGRGeometry* output;

    const char* wkt = mytests[test][0];
    string ok = mytests[test][1];

    try
    {
      auto err = OGRGeometryFactory::createFromWkt(wkt, NULL, &input);
      if (err != OGRERR_NONE)
        TEST_FAILED("Failed to parse input " + std::string(wkt));
      Fmi::OGR::normalizeWindingOrder(input);
    }
    catch (...)
    {
      TEST_FAILED("Failed to parse WKT for testing: " + std::string(mytests[test][0]));
    }
    output = OGR::lineclip(*input, box);
    OGRGeometryFactory::destroyGeometry(input);
    string ret = exportToWkt(*output);

    if (!output->IsValid())
    {
      OGRGeometry* valid = output->MakeValid();
      std::string validstr;
      if (valid != nullptr)
        validstr = OGR::exportToWkt(*valid);
      OGRGeometryFactory::destroyGeometry(output);
      OGRGeometryFactory::destroyGeometry(valid);

      ++errors;
      cerr << "Test " << test;
      cerr << "\n\tinput   :\t" << mytests[test][0] << "\n\texpected:\t" << ok << "\n\tresult  :\t"
           << ret << "\n\tvalid   :\t" << validstr << "\n";
    }
    else
    {
      OGRGeometryFactory::destroyGeometry(output);
      if (ret != ok)
      {
        ++errors;
        cerr << "Test " << test;
        cerr << "\n\tinput   :\t" << mytests[test][0] << "\n\texpected:\t" << ok
             << "\n\tresult  :\t" << ret << "\n";
      }
    }
  }

  if (errors > 0)
  {
    TEST_FAILED("Test failed with " + std::to_string(errors) + " errors");
  }

  TEST_PASSED();
}

// ----------------------------------------------------------------------

void polyclip()
{
  using namespace Fmi;
  using Fmi::Box;
  using OGR::exportToWkt;

  Box box(0, 0, 10, 10, 10, 10);  // 0,0-->10,10 with irrelevant transformation sizes

  // clang-format off
  int ntests = 76;
  char* mytests[76][2] = {
      {"LINESTRING (1 1,1 9,9 9,9 1)",	"LINESTRING (1 1,1 9,9 9,9 1)"},
      {"LINESTRING (-1 -9,-1 11,9 11)",	"GEOMETRYCOLLECTION EMPTY"},
      {"LINESTRING (-1 5,5 5,9 9)",	"LINESTRING (0 5,5 5,9 9)"},
      {"LINESTRING (5 5,8 5,12 5)",	"LINESTRING (5 5,8 5,10 5)"},
      {"LINESTRING (5 -1,5 5,1 2,-3 2,1 6)",	"MULTILINESTRING ((5 0,5 5,1 2,0 2),(0 5,1 6))"},
      {"LINESTRING (0 3,0 5,0 7)",	"GEOMETRYCOLLECTION EMPTY"},
      {"LINESTRING (0 3,0 5,-1 7)",	"GEOMETRYCOLLECTION EMPTY"},
      {"LINESTRING (0 3,0 5,2 7)",	"LINESTRING (0 5,2 7)"},
      {"LINESTRING (2 1,0 0,1 2)",	"LINESTRING (2 1,0 0,1 2)"},
      {"LINESTRING (3 3,0 3,0 5,2 7)",	"MULTILINESTRING ((3 3,0 3),(0 5,2 7))"},
      {"LINESTRING (5 5,10 5,20 5)",	"LINESTRING (5 5,10 5)"},
      {"LINESTRING (3 3,0 6,3 9)",	"LINESTRING (3 3,0 6,3 9)"},
      {"POLYGON ((5 5,6 5,6 6,5 6,5 5))",	"POLYGON ((5 5,6 5,6 6,5 6,5 5))"},
      {"POLYGON ((15 15,16 15,16 16,15 16,15 15))",	"GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((-1 -1,11 -1,11 11,-1 11,-1 -1))",	"POLYGON ((0 0,10 0,10 10,0 10,0 0))"},
      {"POLYGON ((-1 -1,5 -1,5 5,-1 5,-1 -1))",	"POLYGON ((0 0,5 0,5 5,0 5,0 0))"},
      {"POLYGON ((-2 -2,5 -2,5 5,-2 5,-2 -2),(3 3,4 4,4 2,3 3))",	"POLYGON ((0 0,5 0,5 5,0 5,0 0),(3 3,4 4,4 2,3 3))"},
      {"POLYGON ((-2 -2,5 -2,5 5,-2 5,-2 -2),(-1 -1,3 3,3 1,-1 -1))",	"POLYGON ((0 0,3 3,3 1,1 0,5 0,5 5,0 5,0 0))"},
      {"POLYGON ((0 0,10 0,5 10,0 0))",	"POLYGON ((0 0,10 0,5 10,0 0))"},
      {"POLYGON ((5 10,0 0,10 0,5 10))",	"POLYGON ((0 0,10 0,5 10,0 0))"},
      {"POLYGON ((-5 -5,5 -5,5 5,-5 -5))",	"POLYGON ((0 0,5 0,5 5,0 0))"},
      {"POLYGON ((0 0,10 10,0 10,0 0))",	"POLYGON ((0 0,10 10,0 10,0 0))"},
      {"POLYGON ((0 5,10 10,0 10,0 5))",	"POLYGON ((0 5,10 10,0 10,0 5))"},
      {"POLYGON ((0 10,5 0,10 10,0 10))",	"POLYGON ((0 10,5 0,10 10,0 10))"},
      {"POLYGON ((0 10,5 5,10 10,0 10))",	"POLYGON ((0 10,5 5,10 10,0 10))"},
      {"POLYGON ((0 10,0 5,5 10,0 10))",	"POLYGON ((0 5,5 10,0 10,0 5))"},
      {"POLYGON ((0 10,0 5,10 5,0 10))",	"POLYGON ((0 5,10 5,0 10,0 5))"},
      {"POLYGON ((0 10,0 5,10 0,0 10))",	"POLYGON ((0 5,10 0,0 10,0 5))"},
      {"POLYGON ((0 10,0 5,5 0,0 10))",	"POLYGON ((0 5,5 0,0 10,0 5))"},
      {"POLYGON ((0 10,0 5,5 5,0 10))",	"POLYGON ((0 5,5 5,0 10,0 5))"},
      {"POLYGON ((0 10,3 3,7 7,0 10))",	"POLYGON ((0 10,3 3,7 7,0 10))"},
      {"POLYGON ((0 10,5 0,5 5,0 10))",	"POLYGON ((0 10,5 0,5 5,0 10))"},
      {"POLYGON ((0 10,5 0,10 5,0 10))",	"POLYGON ((0 10,5 0,10 5,0 10))"},
      {"POLYGON ((2 5,7 5,5 7,2 5))",	"POLYGON ((2 5,7 5,5 7,2 5))"},
      {"POLYGON ((2 5,7 5,5 10,2 5))",	"POLYGON ((2 5,7 5,5 10,2 5))"},
      {"POLYGON ((0 5,5 5,5 10,0 5))",	"POLYGON ((0 5,5 5,5 10,0 5))"},
      {"POLYGON ((0 5,10 5,5 10,0 5))",	"POLYGON ((0 5,10 5,5 10,0 5))"},
      {"POLYGON ((0 5,10 5,5 7,0 5))",	"POLYGON ((0 5,10 5,5 7,0 5))"},
      {"POLYGON ((-5 10,0 10,0 15,-5 10))",	"GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((-5 10,-5 0,0 5,-5 10))",	"GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((-5 5,0 0,0 10,-5 5))",	"GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((-5 5,0 5,0 10,-5 5))",	"GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((-5 5,0 3,0 7,-5 5))",	"GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((5 5,-5 10,-5 0,5 5))",	"POLYGON ((0.0 2.5,5 5,0.0 7.5,0.0 2.5))"},
      {"POLYGON ((5 0,-5 10,-5 0,5 0))",	"POLYGON ((0 0,5 0,0 5,0 0))"},
      {"POLYGON ((10 0,-10 10,-10 0,10 0))",	"POLYGON ((0 0,10 0,0 5,0 0))"},
      {"POLYGON ((5 0,-5 10,-5 5,5 0))",	"POLYGON ((0.0 2.5,5 0,0 5,0.0 2.5))"},
      {"POLYGON ((10 5,-10 10,-10 0,10 5))",	"POLYGON ((0.0 2.5,10 5,0.0 7.5,0.0 2.5))"},
      {"POLYGON ((10 10,-10 5,-10 0,10 10))",	"POLYGON ((0 5,10 10,0.0 7.5,0 5))"},
      {"POLYGON ((5 5,-5 15,-5 -5,5 5))",	"POLYGON ((0 0,5 5,0 10,0 0))"},
      {"POLYGON ((10 5,-10 15,-10 -5,10 5))",	"POLYGON ((0 0,10 5,0 10,0 0))"},
      {"POLYGON ((5 0,-5 20,-5 0,5 0))",	"POLYGON ((0 0,5 0,0 10,0 0))"},
      {"POLYGON ((10 0,-10 20,-10 0,10 0))",	"POLYGON ((0 0,10 0,0 10,0 0))"},
      {"POLYGON ((5 5,0 15,-10 5,5 5))",	"POLYGON ((0 5,5 5,2.5 10.0,0 10,0 5))"},
      {"POLYGON ((5 5,0 15,-5 -5,5 5))",	"POLYGON ((0 0,5 5,2.5 10.0,0 10,0 0))"},
      {"POLYGON ((5 5,-15 30,-15 -20,5 5))",	"POLYGON ((0 0,1 0,5 5,1 10,0 10,0 0))"},
      {"POLYGON ((5 7,-5 5,5 3,5 7))",	"POLYGON ((0 4,5 3,5 7,0 6,0 4))"},
      {"POLYGON ((5 7,-5 13,5 3,5 7))",	"POLYGON ((0 8,5 3,5 7,0 10,0 8))"},
      {"POLYGON ((6 6,-4 14,4 4,6 6))",	"POLYGON ((0 9,4 4,6 6,1 10,0 10,0 9))"},
      {"POLYGON ((-2 -2,12 -2,12 12,-2 12,-2 -2),(-1 -1,-1 11,11 11,11 -1,-1 -1))",	"GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((-2 -2,12 -2,12 12,-2 12,-2 -2),(1 1,1 9,9 9,9 1,1 1))",	"POLYGON ((0 0,10 0,10 10,0 10,0 0),(1 1,1 9,9 9,9 1,1 1))"},
      {"POLYGON ((5 5,5 -5,15 -5,15 5,5 5),(8 1,9 1,9 -1,8 -1,8 1))",	"POLYGON ((5 0,8 0,8 1,9 1,9 0,10 0,10 5,5 5,5 0))"},
      {"POLYGON ((-6 5,5 -6,5 5,-6 5))",	"POLYGON ((0 0,5 0,5 5,0 5,0 0))"},
      {"POLYGON ((-15 -15,15 -15,15 15,-15 15,-15 -15),(-5 5,5 5,5 -5,-5 -5,-5 5))",	"POLYGON ((0 5,5 5,5 0,10 0,10 10,0 10,0 5))"},
      {"POLYGON ((-15 -15,15 -15,15 15,-15 15,-15 -15),(-6 5,5 5,5 -6,-6 5))",	"POLYGON ((0 5,5 5,5 0,10 0,10 10,0 10,0 5))"},
      {"POLYGON ((-15 -15,15 -15,15 15,-15 15,-15 -15),(-6 5,-6 6,-5 6,-5 5,-6 5))",	"POLYGON ((0 0,10 0,10 10,0 10,0 0))"},
      {"POLYGON ((-15 -15,15 -15,15 15,-15 15,-15 -15),(0 5,-1 5,-1 6,0 6,0 5))",	"POLYGON ((0 0,10 0,10 10,0 10,0 0))"},
      {"POLYGON ((-5 1,5 1,5 9,-5 9,-5 1),(-4 8,4 8,4 2,-4 2,-4 8))",	"POLYGON ((0 1,5 1,5 9,0 9,0 8,4 8,4 2,0 2,0 1))"},
      {"POLYGON ((-5 1,15 1,15 15,-15 15,-15 1),(-1 3,1 3,1 2,-1 2,-1 3))",	"POLYGON ((0 1,10 1,10 10,0 10,0 3,1 3,1 2,0 2,0 1))"},
      {"POLYGON ((1 1,10 1,10 9,1 9,1 1),(5 5,5 6,6 5,5 5))",	"POLYGON ((1 1,10 1,10 9,1 9,1 1),(5 5,5 6,6 5,5 5))"},
      {"POLYGON ((1 9,1 1,10 1,10 9,1 9),(5 5,5 6,6 5,5 5))",	"POLYGON ((1 1,10 1,10 9,1 9,1 1),(5 5,5 6,6 5,5 5))"},
      {"POLYGON ((10 9,1 9,1 1,10 1,10 9),(5 5,5 6,6 5,5 5))",	"POLYGON ((1 1,10 1,10 9,1 9,1 1),(5 5,5 6,6 5,5 5))"},
      {"POLYGON ((10 1,10 9,1 9,1 1,10 1),(5 5,5 6,6 5,5 5))",	"POLYGON ((1 1,10 1,10 9,1 9,1 1),(5 5,5 6,6 5,5 5))"},
      {"POLYGON ((1 1,10 1,10 9,1 9,1 1),(6 5,5 5,5 6,6 5))",	"POLYGON ((1 1,10 1,10 9,1 9,1 1),(5 5,5 6,6 5,5 5))"},
      {"POLYGON ((1 1,10 1,10 9,1 9,1 1),(5 6,6 5,5 5,5 6))",	"POLYGON ((1 1,10 1,10 9,1 9,1 1),(5 5,5 6,6 5,5 5))"},
      {"POLYGON ((1 1,10 1,10 9,1 9,1 1),(5 5,5 6,6 5,5 5))",	"POLYGON ((1 1,10 1,10 9,1 9,1 1),(5 5,5 6,6 5,5 5))"}
  };
  // clang-format on

  int errors = 0;
  for (int test = 0; test < ntests; ++test)
  {
    OGRGeometry* input;
    OGRGeometry* output;

    const char* wkt = mytests[test][0];
    string ok = mytests[test][1];

    try
    {
      auto err = OGRGeometryFactory::createFromWkt(wkt, NULL, &input);
      if (err != OGRERR_NONE)
        TEST_FAILED("Failed to parse input " + std::string(wkt));
      Fmi::OGR::normalizeWindingOrder(input);
    }
    catch (...)
    {
      TEST_FAILED("Failed to parse WKT for testing: " + std::string(mytests[test][0]));
    }
    output = OGR::polyclip(*input, box);
    string ret = exportToWkt(*output);
    OGRGeometryFactory::destroyGeometry(input);

    if (!output->IsValid())
    {
      OGRGeometry* valid = output->MakeValid();
      std::string validstr;
      if (valid != nullptr)
        validstr = OGR::exportToWkt(*valid);
      OGRGeometryFactory::destroyGeometry(output);
      OGRGeometryFactory::destroyGeometry(valid);

      ++errors;
      cerr << "Test " << test;
      cerr << "\n\tinput   :\t" << mytests[test][0] << "\n\texpected:\t" << ok << "\n\tresult  :\t"
           << ret << "\n\tvalid   :\t" << validstr << "\n";
    }
    else
    {
      OGRGeometryFactory::destroyGeometry(output);
      if (ret != ok)
      {
        ++errors;
        cerr << "Test " << test;
        cerr << "\n\tinput   :\t" << mytests[test][0] << "\n\texpected:\t" << ok
             << "\n\tresult  :\t" << ret << "\n";
      }
    }
  }

  if (errors > 0)
  {
    TEST_FAILED("Test failed with " + std::to_string(errors) + " errors");
  }

  TEST_PASSED();
}

// ----------------------------------------------------------------------

void polyclip_spike()
{
  using namespace Fmi;
  using Fmi::Box;
  using OGR::exportToWkt;

  Box box(0, 0, 10, 10, 10, 10);  // 0,0-->10,10 with irrelevant transformation sizes

  // This worked fine with 1e-10, but at 1e-20 the accuracy is not sufficient and the result
  // should be empty
  std::string wkt = "POLYGON ((-1 5,1e-20 5,-1 0,-1 5))";
  string ok = "GEOMETRYCOLLECTION EMPTY";

  OGRGeometry* input;
  OGRGeometry* output;

  try
  {
    auto err = OGRGeometryFactory::createFromWkt(wkt.c_str(), NULL, &input);
    if (err != OGRERR_NONE)
      TEST_FAILED("Failed to parse input " + wkt);
    Fmi::OGR::normalizeWindingOrder(input);
  }
  catch (...)
  {
    TEST_FAILED("Failed to parse WKT for testing: " + wkt);
  }
  output = OGR::polyclip(*input, box);
  string ret = exportToWkt(*output);
  OGRGeometryFactory::destroyGeometry(input);

  if (!output->IsValid())
  {
    OGRGeometry* valid = output->MakeValid();
    std::string validstr;
    if (valid != nullptr)
      validstr = OGR::exportToWkt(*valid);
    OGRGeometryFactory::destroyGeometry(output);
    OGRGeometryFactory::destroyGeometry(valid);
    TEST_FAILED("Failed\n\tInput   : " + wkt + "\n\tExpected: " + ok + "\n\tGot    : " + ret +
                "\n\tValid   : " + validstr);
  }

  OGRGeometryFactory::destroyGeometry(output);
  if (ret != ok)
    TEST_FAILED("\n\tInput   : " + wkt + "\n\tExpected: " + ok + "\n\tGot     : " + ret);

  TEST_PASSED();
}

// ----------------------------------------------------------------------

// Cases where the intersection points of a sliver just outside the box are less than an ulp
// apart or coincide. Rounding errors used to swap the exit and entry points along the edge,
// and the polygon was closed around the entire box. A hole touching the box at a single point
// used to become the result instead of the box minus the hole. The clipped area is compared
// with the exact intersection, in both ring orientations.

void polyclip_robustness()
{
  using namespace Fmi;
  using Fmi::Box;

  Box box(0, 0, 10, 10, 10, 10);  // 0,0-->10,10 with irrelevant transformation sizes

  OGRPolygon boxpoly;
  {
    auto* ring = new OGRLinearRing;
    ring->addPoint(0, 0);
    ring->addPoint(10, 0);
    ring->addPoint(10, 10);
    ring->addPoint(0, 10);
    ring->addPoint(0, 0);
    boxpoly.addRingDirectly(ring);
  }

  // clang-format off
  std::vector<std::string> mytests = {
      // Hole vertex outside the box by less than the precision of the intersection points
      "POLYGON ((-10 -10,20 -10,20 20,-10 20,-10 -10),(-1e-20 5,5 6,5 4,-1e-20 5))",
      "POLYGON ((-10 -10,20 -10,20 20,-10 20,-10 -10),(5 10.00000000000001,4 5,6 5,5 10.00000000000001))",
      "POLYGON ((-1000000000000 -1000000000000,1000000000000 -1000000000000,1000000000000 1000000000000,-1000000000000 1000000000000,-1000000000000 -1000000000000),(4.798654209377729 9.999845869865974,2.381278539053547 10.000007917450663,2.4994040184774966 9.999999998967464,3.5126722633311696 2.0531351778429334,4.798654209377729 9.999845869865974))",
      // Intersection with a segment from a distant vertex accumulated rounding errors
      "POLYGON ((9.999994007405794 6.2030820591167295,1.845236007112419 4.7184450590915965,9.867205092055046 7548.414537834283,10.000000372812707 5.841536482735888,9.999994007405794 6.2030820591167295))",
      "POLYGON ((9.99999999999996 3.099788092934694,10.000000202694 5.116585857412284,9.996543720861549 -34386.742171168175,1.74964659866491 6.453386938357529,9.99999999999996 3.099788092934694))",
      // Exit and entry points around a vertex just outside the box a fraction of an ulp apart
      "POLYGON ((7.49793926976447 9.999999992864785,10.068302569363548 10.000041123249426,7.145813959891749 9.99999435823351,3.8009826933570947 0.592733622170374,7.49793926976447 9.999999992864785))",
      "POLYGON ((8.28387425389983 9.999998728381446,10.062775192689546 10.000003144219926,8.790353392284123 9.999999985635304,3.0987496706471234 2.0455413851671485,8.28387425389983 9.999998728381446))",
      // Coinciding exit and entry points. OGRLinearRing::isClockwise() also misjudges the
      // orientation of this ring due to the spike at the lowest vertex.
      "POLYGON ((9.999999999999979 3.424948808652351,10.000000000062462 1.3840472507097399,9.99999986628665 4370.920166242484,2.9552376090990116 3.7414632425033565,9.999999999999979 3.424948808652351))"};
  // clang-format on

  int errors = 0;
  for (const auto& wkt : mytests)
  {
    for (int reversed = 0; reversed < 2; reversed++)
    {
      OGRGeometry* input = nullptr;
      if (OGRGeometryFactory::createFromWkt(wkt.c_str(), nullptr, &input) != OGRERR_NONE)
        TEST_FAILED("Failed to parse input " + wkt);
      if (reversed)
        for (auto* ring : *input->toPolygon())
          ring->reversePoints();

      std::unique_ptr<OGRGeometry> exact(input->Intersection(&boxpoly));
      const double expected = exact->toPolygon()->get_Area();

      Fmi::OGR::normalizeWindingOrder(input);
      std::unique_ptr<OGRGeometry> output(OGR::polyclip(*input, box));
      OGRGeometryFactory::destroyGeometry(input);

      double area = 0;
      if (output->getGeometryType() == wkbPolygon)
        area = output->toPolygon()->get_Area();
      else if (output->getGeometryType() == wkbMultiPolygon)
        area = output->toMultiPolygon()->get_Area();

      if (std::abs(area - expected) > 1e-9)
      {
        ++errors;
        std::cerr << "\n\tinput   :\t" << wkt << (reversed ? " (reversed)" : "")
                  << "\n\texpected area:\t" << expected << "\n\tresult area  :\t" << area
                  << "\n\tresult  :\t" << OGR::exportToWkt(*output) << "\n";
      }
    }
  }

  if (errors > 0)
    TEST_FAILED("Test failed with " + std::to_string(errors) + " errors");

  TEST_PASSED();
}

// ----------------------------------------------------------------------

// Randomized tests with slivers which leave the box and return with nearly coincident
// intersection points, through an edge or a corner, with one to four outside vertices, as shells
// and as holes, in several boxes and in both orientations. Rounding errors used to swap the exit
// and entry points so that the polygon was wrapped around the entire box. The same tests exist
// in GEOS for RectangleIntersection, which originates from this code.

namespace RandomSlivers
{
using Point = std::pair<double, double>;
using Points = std::vector<Point>;

// std::mt19937_64 produces the same sequence on all platforms, unlike the standard distributions
struct Generator
{
  std::mt19937_64 rng{20261113};

  double uniform(double lo, double hi)
  {
    return lo + (hi - lo) * static_cast<double>(rng() >> 11) * 0x1.0p-53;
  }
  std::size_t pick(std::size_t n) { return static_cast<std::size_t>(rng() % n); }

  // A positive distance from 1e-14 to about 3 in units of a tenth of the box size
  double distance(double unit) { return unit * std::pow(10.0, uniform(-14, 0.5)); }

  // The distances may be below the precision of the coordinates, the points are kept at
  // least an ulp inside or outside
  double inside(double limit, double unit)
  {
    return std::min(limit - distance(unit), std::nextafter(limit, -1e300));
  }
  double outside(double limit, double unit)
  {
    return std::max(limit + distance(unit), std::nextafter(limit, 1e300));
  }

  // A polygon ring which exits the box at A and returns at B with nearly coincident
  // intersection points. With corner=false the excursion is beyond the top edge, otherwise in
  // the top right corner region. The result is rotated to a random edge or corner.
  Points sliver(const Fmi::Box& box, bool corner)
  {
    const double steps[] = {1e-15, 1e-12, 1e-9, 1e-6, 1e-3, 1};
    const double offsets[] = {0, 1, -1, 2, -2, 5, -5, 1e3, -1e3};
    const double unit = (box.xmax() - box.xmin()) / 10;
    Points pts;

    // Inside point A and the first outside point V
    Point a;
    Point v;
    if (corner)
    {
      a = {inside(box.xmax(), unit), inside(box.ymax(), unit)};
      v = {outside(box.xmax(), unit), outside(box.ymax(), unit)};
    }
    else
    {
      a = {box.xmin() + unit * uniform(1, 9), inside(box.ymax(), unit)};
      v = {a.first + unit * uniform(-3, 3), outside(box.ymax(), unit)};
    }
    pts.push_back(a);
    pts.push_back(v);

    // More outside vertices staying beyond the top edge or in the corner region
    const std::size_t k = pick(4);
    for (std::size_t j = 0; j < k; j++)
    {
      const double t = steps[pick(6)] * unit;
      Point c = pts.back();
      c.first += uniform(-1, 1) * t;
      c.second = std::max(std::nextafter(box.ymax(), 1e300), c.second + uniform(-1, 1) * t);
      if (corner)
        c.first = std::max(std::nextafter(box.xmax(), 1e300), c.first);
      pts.push_back(c);
    }
    const Point last = pts.back();

    // The point P where V-A crosses the boundary, and a target Q a few ulps from it
    const double ty = (box.ymax() - v.second) / (a.second - v.second);
    const double tx = (corner ? (box.xmax() - v.first) / (a.first - v.first) : 0);
    const double t = std::max(tx, ty);
    Point q{v.first + t * (a.first - v.first), v.second + t * (a.second - v.second)};
    const double offset = offsets[pick(9)] * 2.2e-16;
    if (ty >= tx)
    {
      q.second = box.ymax();
      q.first += offset * std::fabs(q.first);
    }
    else
    {
      q.first = box.xmax();
      q.second += offset * std::fabs(q.second);
    }

    // Continue from the last outside point through Q to an inside point B
    const double mu = std::pow(10.0, uniform(-12, 0));
    pts.emplace_back(q.first + (q.first - last.first) * mu,
                     q.second + (q.second - last.second) * mu);
    pts.emplace_back(box.xmin() + unit * uniform(1, 8), box.ymin() + unit * uniform(0.5, 3));

    // Rotate to a random edge around the center of the box
    const double cx = (box.xmin() + box.xmax()) / 2;
    const double cy = (box.ymin() + box.ymax()) / 2;
    const std::size_t rot = pick(4);
    for (auto& c : pts)
      for (std::size_t i = 0; i < rot; i++)
        c = {cx - (c.second - cy), cy + (c.first - cx)};

    pts.push_back(pts.front());
    return pts;
  }
};

// The test boxes: the unit test box, web mercator tiles at zoom levels 10 and 0, a degree tile
// and a tiny box
std::vector<Fmi::Box> boxes()
{
  const double world = 20037508.342789244;
  return {Fmi::Box(0, 0, 10, 10, 10, 10),
          Fmi::Box(
              2504688.542848654, 8766409.899970295, 2543824.3013306563, 8805545.65845231, 256, 256),
          Fmi::Box(-world, -world, world, world, 256, 256),
          Fmi::Box(24.5, 60.25, 24.75, 60.5, 256, 256),
          Fmi::Box(1e-3, 2e-3, 1.1e-3, 2.1e-3, 256, 256)};
}

OGRLinearRing* make_ogr_ring(const Points& pts, bool reversed)
{
  auto* ring = new OGRLinearRing;
  for (const auto& p : pts)
    ring->addPoint(p.first, p.second);
  if (reversed)
    ring->reversePoints();
  return ring;
}

std::unique_ptr<geos::geom::CoordinateSequence> make_sequence(const Points& pts)
{
  auto seq = std::make_unique<geos::geom::CoordinateSequence>();
  for (const auto& p : pts)
    seq->add(geos::geom::CoordinateXY(p.first, p.second));
  return seq;
}

std::unique_ptr<geos::geom::LinearRing> make_geos_ring(const geos::geom::GeometryFactory& factory,
                                                       const Points& pts)
{
  return factory.createLinearRing(make_sequence(pts));
}

double area(const OGRGeometry& geom)
{
  if (const auto* poly = dynamic_cast<const OGRPolygon*>(&geom))
    return poly->get_Area();
  if (const auto* coll = dynamic_cast<const OGRGeometryCollection*>(&geom))
    return coll->get_Area();
  return 0;
}

// Line clipping returns polygons for parts reconnected into closed rings
double length(const OGRGeometry& geom)
{
  if (const auto* line = dynamic_cast<const OGRLineString*>(&geom))
    return line->get_Length();
  if (const auto* poly = dynamic_cast<const OGRPolygon*>(&geom))
  {
    double sum = 0;
    for (const auto* ring : *poly)
      sum += ring->get_Length();
    return sum;
  }
  if (const auto* coll = dynamic_cast<const OGRGeometryCollection*>(&geom))
  {
    double sum = 0;
    for (const auto* part : *coll)
      sum += length(*part);
    return sum;
  }
  return 0;
}

std::unique_ptr<geos::geom::Geometry> to_geos(const OGRGeometry& geom)
{
  std::vector<unsigned char> wkb(geom.WkbSize());
  geom.exportToWkb(wkbNDR, wkb.data(), wkbVariantIso);
  std::istringstream in(std::string(wkb.begin(), wkb.end()));
  geos::io::WKBReader reader;
  return reader.read(in);
}

// The polygonal part of a GEOS result, OverlayNG may also produce lines where rings touch the
// box
std::unique_ptr<geos::geom::Geometry> polygonal(const geos::geom::GeometryFactory& factory,
                                                const geos::geom::Geometry& geom)
{
  std::vector<const geos::geom::Polygon*> polygons;
  geos::geom::util::PolygonExtracter::getPolygons(geom, polygons);
  std::vector<std::unique_ptr<geos::geom::Geometry>> parts;
  for (const auto* poly : polygons)
    parts.push_back(poly->clone());
  return factory.buildGeometry(std::move(parts));
}

// The lengths of the parts of a segment inside the box and along the box boundary
std::pair<double, double> segment_parts(const geos::geom::GeometryFactory& factory,
                                        const geos::geom::Geometry& geosbox,
                                        const Fmi::Box& box,
                                        const Point& p1,
                                        const Point& p2)
{
  using geos::operation::overlayng::OverlayNG;
  auto segment = factory.createLineString(make_sequence({p1, p2}));
  auto part = OverlayNG::overlay(segment.get(), &geosbox, OverlayNG::INTERSECTION);
  if (part->isEmpty() || part->getDimension() != 1)
    return {0, 0};
  auto coords = part->getCoordinates();
  const auto& s = coords->getAt<geos::geom::CoordinateXY>(0);
  const auto& e = coords->getAt<geos::geom::CoordinateXY>(coords->size() - 1);
  if ((s.x == e.x && (s.x == box.xmin() || s.x == box.xmax())) ||
      (s.y == e.y && (s.y == box.ymin() || s.y == box.ymax())))
    return {0, part->getLength()};
  return {part->getLength(), 0};
}

// Polygons: the area of the result must equal the area of the floating precision GEOS OverlayNG
// result, and their symmetric difference must have no area. Geometry::intersection is not used
// since its snapping fallback would collapse the slivers. With use_shape the polygons are
// clipped with a Shape_rect instead of a Box.
void polygons(bool keep_inside, bool use_shape = false)
{
  using geos::operation::overlayng::OverlayNG;

  auto factory = geos::geom::GeometryFactory::create();
  Generator gen;

  for (const auto& box : boxes())
  {
    const double unit = (box.xmax() - box.xmin()) / 10;
    const double cx = (box.xmin() + box.xmax()) / 2;
    const double cy = (box.ymin() + box.ymax()) / 2;
    const double big = 1e5 * unit;
    const Points shell = {{cx - big, cy - big},
                          {cx + big, cy - big},
                          {cx + big, cy + big},
                          {cx - big, cy + big},
                          {cx - big, cy - big}};
    const Points boxpts = {{box.xmin(), box.ymin()},
                           {box.xmax(), box.ymin()},
                           {box.xmax(), box.ymax()},
                           {box.xmin(), box.ymax()},
                           {box.xmin(), box.ymin()}};
    auto geosbox = factory->createPolygon(factory->createLinearRing(make_sequence(boxpts)));
    Fmi::Shape_sptr shape =
        std::make_shared<Fmi::Shape_rect>(box.xmin(), box.ymin(), box.xmax(), box.ymax());
    int tested = 0;
    int errors = 0;

    for (int n = 0; n < 2000; n++)
    {
      const auto sliver = gen.sliver(box, n % 4 >= 2);
      const bool hole = (n % 2 == 1);

      std::unique_ptr<geos::geom::Polygon> geospoly;
      if (hole)
      {
        std::vector<std::unique_ptr<geos::geom::LinearRing>> holes;
        holes.push_back(factory->createLinearRing(make_sequence(sliver)));
        geospoly = factory->createPolygon(factory->createLinearRing(make_sequence(shell)),
                                          std::move(holes));
      }
      else
        geospoly = factory->createPolygon(factory->createLinearRing(make_sequence(sliver)));

      // The construction may produce a self-intersecting polygon
      if (!geospoly->isValid())
        continue;

      std::unique_ptr<geos::geom::Geometry> exact;
      try
      {
        exact = polygonal(
            *factory,
            *OverlayNG::overlay(geospoly.get(),
                                geosbox.get(),
                                keep_inside ? OverlayNG::INTERSECTION : OverlayNG::DIFFERENCE));
      }
      catch (const geos::util::TopologyException&)
      {
        continue;
      }

      const double tolerance = 1e-9 * (box.xmax() - box.xmin()) * (box.ymax() - box.ymin()) +
                               1e-14 * geospoly->getArea();

      for (int reversed = 0; reversed < 2; reversed++)
      {
        OGRPolygon input;
        if (hole)
          input.addRingDirectly(make_ogr_ring(shell, reversed));
        input.addRingDirectly(make_ogr_ring(sliver, reversed));
        Fmi::OGR::normalizeWindingOrder(&input);

        ++tested;
        std::unique_ptr<OGRGeometry> output;
        if (use_shape)
          output.reset(keep_inside ? Fmi::OGR::polyclip(input, shape)
                                   : Fmi::OGR::polycut(input, shape));
        else
          output.reset(keep_inside ? Fmi::OGR::polyclip(input, box)
                                   : Fmi::OGR::polycut(input, box));
        std::string problem;
        if (std::abs(area(*output) - exact->getArea()) > tolerance)
          problem = "area";
        else
        {
          try
          {
            auto diff =
                OverlayNG::overlay(to_geos(*output).get(), exact.get(), OverlayNG::SYMDIFFERENCE);
            if (diff->getArea() > tolerance)
              problem = "symmetric difference";
          }
          catch (const geos::util::TopologyException&)
          {
            // Results touching the box at a single point may be self-touching rings which
            // OverlayNG cannot always process
          }
        }

        if (!problem.empty() && ++errors <= 5)
        {
          std::cerr << "\n\tproblem :\t" << problem << "\n\tinput   :\t"
                    << Fmi::OGR::exportToWkt(input, 17) << "\n\texpected area:\t"
                    << exact->getArea() << "\n\tresult area  :\t" << area(*output)
                    << "\n\tresult  :\t" << Fmi::OGR::exportToWkt(*output, 17) << "\n";
        }
      }
    }

    if (tested < 500)
      TEST_FAILED("Only " + std::to_string(tested) + " valid random polygons");
    if (errors > 0)
      TEST_FAILED("Test failed with " + std::to_string(errors) + " errors out of " +
                  std::to_string(tested));
  }
}

// Lines and polygon boundaries: the length of the result must equal the sum of the lengths of
// the parts of the individual segments inside the box (clipping) or outside it (cutting),
// excluding parts travelling along the box boundary. The segments are processed separately,
// since OverlayNG would dissolve the nearly overlapping segments of the slivers.
void lines(bool keep_inside)
{
  auto factory = geos::geom::GeometryFactory::create();
  Generator gen;

  for (const auto& box : boxes())
  {
    const Points boxpts = {{box.xmin(), box.ymin()},
                           {box.xmax(), box.ymin()},
                           {box.xmax(), box.ymax()},
                           {box.xmin(), box.ymax()},
                           {box.xmin(), box.ymin()}};
    auto geosbox = factory->createPolygon(factory->createLinearRing(make_sequence(boxpts)));
    const double tolerance = 1e-9 * (box.xmax() - box.xmin());
    int tested = 0;
    int errors = 0;

    for (int n = 0; n < 1000; n++)
    {
      const auto sliver = gen.sliver(box, n % 2 == 1);

      double inside = 0;
      double total = 0;
      double boundary = 0;
      try
      {
        for (std::size_t i = 1; i < sliver.size(); i++)
        {
          const auto parts = segment_parts(*factory, *geosbox, box, sliver[i - 1], sliver[i]);
          inside += parts.first;
          boundary += parts.second;
          total += std::hypot(sliver[i].first - sliver[i - 1].first,
                              sliver[i].second - sliver[i - 1].second);
        }
      }
      catch (const geos::util::TopologyException&)
      {
        continue;
      }
      const double expected = (keep_inside ? inside : total - inside - boundary);

      for (int reversed = 0; reversed < 2; reversed++)
      {
        OGRLineString line;
        for (const auto& p : sliver)
          line.addPoint(p.first, p.second);
        if (reversed)
          line.reversePoints();
        OGRPolygon poly;
        poly.addRingDirectly(make_ogr_ring(sliver, reversed));

        for (const OGRGeometry* input :
             {static_cast<const OGRGeometry*>(&line), static_cast<const OGRGeometry*>(&poly)})
        {
          ++tested;
          std::unique_ptr<OGRGeometry> output(keep_inside ? Fmi::OGR::lineclip(*input, box)
                                                          : Fmi::OGR::linecut(*input, box));
          if (std::abs(length(*output) - expected) > tolerance && ++errors <= 5)
          {
            std::cerr << "\n\tinput   :\t" << Fmi::OGR::exportToWkt(*input, 17)
                      << "\n\texpected length:\t" << expected << "\n\tresult length  :\t"
                      << length(*output) << "\n\tresult  :\t" << Fmi::OGR::exportToWkt(*output, 17)
                      << "\n";
          }
        }
      }
    }

    if (errors > 0)
      TEST_FAILED("Test failed with " + std::to_string(errors) + " errors out of " +
                  std::to_string(tested));
  }
}
}  // namespace RandomSlivers

// A degenerate polygon whose exterior touches itself at several points of the same clipped
// line. Splitting the line at the later touching points used to read past the end of the
// line, which crashed or was reported by the address sanitizer. The input is not valid,
// hence only surviving the cut is tested.
void polycut_shape_multiple_touches()
{
  const std::string wkt =
      "POLYGON ((12.5 5.0,12.5 5.0,12.5 7.5,12.5 7.5,12.5 7.5,10.0 7.5,10 10,10 10,7.5 10.0,"
      "7.5 10.0,7.5 10.0,7.5 12.5,7.5 10.0,5.0 12.5,5.0 12.5,5.0 12.5,2.5 10.0,2.5 12.5,"
      "2.5 10.0,2.5 10.0,0 10,0 10,0 10,-0.0 7.5,-0.0 7.5,-2.5 7.5,-2.5 7.5,-2.5 5.0,-2.5 5.0,"
      "0 5,-2.5 2.5,-2.5 2.5,-2.5 2.5,0.0 2.5,0 0,0 0,0 0,2.5 -0.0,2.5 -0.0,2.5 -0.0,5.0 -2.5,"
      "5.0 -2.5,5.0 -2.5,7.5 -2.5,7.5 -0.0,7.5 -2.5,7.5 -0.0,10 0,10 0,10 0,10.0 2.5,10.0 2.5,"
      "12.5 2.5,12.5 2.5,12.5 5.0),(7.29288296196656 8.94717011971938,"
      "7.29288296196656 8.98520437915821,7.33091722140539 8.98520437915821,"
      "7.33091722140539 8.94717011971938,7.29288296196656 8.94717011971938))";

  OGRGeometry* input = nullptr;
  if (OGRGeometryFactory::createFromWkt(wkt.c_str(), nullptr, &input) != OGRERR_NONE)
    TEST_FAILED("Failed to parse input " + wkt);

  Fmi::Shape_sptr shape = std::make_shared<Fmi::Shape_rect>(2.5, 0, 7.5, 5);
  std::unique_ptr<OGRGeometry> output(Fmi::OGR::polycut(*input, shape));
  OGRGeometryFactory::destroyGeometry(input);

  if (!output)
    TEST_FAILED("No result from polycut");

  TEST_PASSED();
}

void polyclip_randomized()
{
  RandomSlivers::polygons(true);
  TEST_PASSED();
}

void polycut_randomized()
{
  RandomSlivers::polygons(false);
  TEST_PASSED();
}

void lineclip_randomized()
{
  RandomSlivers::lines(true);
  TEST_PASSED();
}

void linecut_randomized()
{
  RandomSlivers::lines(false);
  TEST_PASSED();
}

// Corner cases found by the randomized tests
void clip_corner_cases()
{
  using namespace Fmi;
  Box box(0, 0, 10, 10, 10, 10);

  // clang-format off
  std::vector<std::pair<std::string, std::string>> mytests = {
      // A segment nearly parallel to the top edge passes the top right corner 1e-16 above it,
      // and enters the box through the top edge. The rounded crossing with the right edge is
      // exactly at the corner, which used to be taken as the entry point.
      {"LINESTRING (10.841667461377764 10.00000000000071,9.995668304627111 9.999999999999996)",
       "LINESTRING (9.999877255655722 10,9.995668304627111 9.999999999999996)"},
      // A line going in and straight back out keeps both segments
      {"LINESTRING (-1 5,5 5,-1 5)", "LINESTRING (0 5,5 5,0 5)"}};
  // clang-format on

  int errors = 0;
  for (const auto& test : mytests)
  {
    OGRGeometry* input = nullptr;
    if (OGRGeometryFactory::createFromWkt(test.first.c_str(), nullptr, &input) != OGRERR_NONE)
      TEST_FAILED("Failed to parse input " + test.first);
    OGRGeometry* expected = nullptr;
    if (OGRGeometryFactory::createFromWkt(test.second.c_str(), nullptr, &expected) != OGRERR_NONE)
      TEST_FAILED("Failed to parse expected result " + test.second);
    std::unique_ptr<OGRGeometry> output(OGR::lineclip(*input, box));
    OGRGeometryFactory::destroyGeometry(input);

    // Compare the coordinates with a tolerance far below the errors being tested
    const auto* line = dynamic_cast<const OGRLineString*>(output.get());
    const auto* ok = expected->toLineString();
    bool same = (line != nullptr && line->getNumPoints() == ok->getNumPoints());
    for (int i = 0; same && i < ok->getNumPoints(); i++)
      same = (std::abs(line->getX(i) - ok->getX(i)) < 1e-12 &&
              std::abs(line->getY(i) - ok->getY(i)) < 1e-12);
    OGRGeometryFactory::destroyGeometry(expected);

    if (!same)
    {
      ++errors;
      std::cerr << "\n\tinput   :\t" << test.first << "\n\texpected:\t" << test.second
                << "\n\tresult  :\t" << OGR::exportToWkt(*output, 17) << "\n";
    }
  }
  if (errors > 0)
    TEST_FAILED("Test failed with " + std::to_string(errors) + " errors");
  TEST_PASSED();
}

// Every polygon of a geometry the other way around
void reverse_polygons(OGRGeometry* geom)
{
  if (auto* poly = dynamic_cast<OGRPolygon*>(geom))
  {
    for (auto* ring : *poly)
      ring->reversePoints();
  }
  else if (auto* coll = dynamic_cast<OGRGeometryCollection*>(geom))
  {
    for (int i = 0; i < coll->getNumGeometries(); i++)
      reverse_polygons(coll->getGeometryRef(i));
  }
}

// Polygons which have nothing inside the box: far from it in each direction, outside it by a
// hair, touching it from the outside, or bent around a corner of it so that only the bounding
// boxes overlap. Each one is clipped alone, and then as a member of a multipolygon and of a
// collection in every position, where the other members must come out as if it was not there.
// Both ring orientations are tried: a polygon wholly inside the box keeps the orientation it
// came with, and the lines of a clipped polygon follow its rings.

void clip_outside_box()
{
  using namespace Fmi;
  Box box(0, 0, 10, 10, 10, 10);

  // clang-format off
  const std::vector<std::string> outside = {
      // far away to the left, right, below and above
      "((-30 2,-20 2,-20 8,-30 8,-30 2))",
      "((20 2,30 2,30 8,20 8,20 2))",
      "((2 -30,8 -30,8 -20,2 -20,2 -30))",
      "((2 20,8 20,8 30,2 30,2 20))",
      // far away beyond the corners
      "((-30 -30,-20 -30,-20 -20,-30 -20,-30 -30))",
      "((20 -30,30 -30,30 -20,20 -20,20 -30))",
      "((-30 20,-20 20,-20 30,-30 30,-30 20))",
      "((20 20,30 20,30 30,20 30,20 20))",
      // much larger than the box, with a hole
      "((-5000 -4000,-1000 -4000,-1000 6000,-5000 6000,-5000 -4000),(-4000 -3000,-4000 5000,-2000 5000,-2000 -3000,-4000 -3000))",
      // beside the box at a distance which no intersection could resolve
      "((-5 2,-1e-300 2,-1e-300 8,-5 8,-5 2))",
      "((10.000000000000002 2,15 2,15 8,10.000000000000002 8,10.000000000000002 2))",
      "((2 -5,8 -5,8 -1e-300,2 -1e-300,2 -5))",
      "((2 10.000000000000002,8 10.000000000000002,8 15,2 15,2 10.000000000000002))",
      // touching the box from the outside: along an edge, at a corner, with one vertex
      "((-5 2,0 2,0 8,-5 8,-5 2))",
      "((-5 -5,0 -5,0 0,-5 0,-5 -5))",
      "((-5 3,0 5,-5 7,-5 3))",
      "((10 10,15 10,15 15,10 15,10 10))",
      // bent around the lower left corner: the bounding box covers the box
      "((-5 -5,15 -5,15 -1,-1 -1,-1 15,-5 15,-5 -5))",
      // a ring around the box at a distance: the box is in the hole
      "((-50 -50,50 -50,50 50,-50 50,-50 -50),(-20 -20,-20 20,20 20,20 -20,-20 -20))"};
  // clang-format on

  // Members with something in the box, and what remains of them
  const std::string inside = "((2 2,4 2,4 4,2 4,2 2))";
  const std::string across = "((8 4,12 4,12 6,8 6,8 4))";

  const std::string nothing = "GEOMETRYCOLLECTION EMPTY";

  // What remains of the two, as polygons and as lines, by the orientation of the input
  const std::string polygons[2] = {
      "MULTIPOLYGON (((2 2,4 2,4 4,2 4,2 2)),((8 4,10 4,10 6,8 6,8 4)))",
      "MULTIPOLYGON (((2 2,2 4,4 4,4 2,2 2)),((8 4,10 4,10 6,8 6,8 4)))"};
  const std::string lines[2] = {
      "GEOMETRYCOLLECTION (POLYGON ((2 2,4 2,4 4,2 4,2 2)),LINESTRING (10 6,8 6,8 4,10 4))",
      "GEOMETRYCOLLECTION (POLYGON ((2 2,2 4,4 4,4 2,2 2)),LINESTRING (10 4,8 4,8 6,10 6))"};

  int errors = 0;

  auto check = [&box, &errors](const std::string& wkt,
                               bool reversed,
                               const std::string& ok_polygons,
                               const std::string& ok_lines)
  {
    OGRGeometry* geom = nullptr;
    if (OGRGeometryFactory::createFromWkt(wkt.c_str(), nullptr, &geom) != OGRERR_NONE)
      throw std::runtime_error("Failed to parse input " + wkt);
    std::unique_ptr<OGRGeometry> input(geom);

    if (reversed)
      reverse_polygons(input.get());

    std::unique_ptr<OGRGeometry> clipped(OGR::polyclip(*input, box));
    std::string ret = OGR::exportToWkt(*clipped);
    if (ret != ok_polygons)
    {
      ++errors;
      std::cerr << "\n\tpolyclip:\t" << wkt << (reversed ? " (reversed)" : "") << "\n\texpected:\t"
                << ok_polygons << "\n\tresult  :\t" << ret << "\n";
    }

    clipped.reset(OGR::lineclip(*input, box));
    ret = OGR::exportToWkt(*clipped);
    if (ret != ok_lines)
    {
      ++errors;
      std::cerr << "\n\tlineclip:\t" << wkt << (reversed ? " (reversed)" : "") << "\n\texpected:\t"
                << ok_lines << "\n\tresult  :\t" << ret << "\n";
    }
  };

  for (const auto& far : outside)
  {
    for (int reversed = 0; reversed < 2; reversed++)
    {
      // alone
      check("POLYGON " + far, reversed != 0, nothing, nothing);
      // the only member
      check("MULTIPOLYGON (" + far + ")", reversed != 0, nothing, nothing);
      // the first, the middle and the last member
      check("MULTIPOLYGON (" + far + "," + inside + "," + across + ")",
            reversed != 0,
            polygons[reversed],
            lines[reversed]);
      check("MULTIPOLYGON (" + inside + "," + far + "," + across + ")",
            reversed != 0,
            polygons[reversed],
            lines[reversed]);
      check("MULTIPOLYGON (" + inside + "," + across + "," + far + ")",
            reversed != 0,
            polygons[reversed],
            lines[reversed]);
      // in a collection, also nested
      check(
          "GEOMETRYCOLLECTION (POLYGON " + far + ",POLYGON " + inside + ",POLYGON " + across + ")",
          reversed != 0,
          polygons[reversed],
          lines[reversed]);
      check("GEOMETRYCOLLECTION (POLYGON " + inside + ",GEOMETRYCOLLECTION (POLYGON " + far +
                ",MULTIPOLYGON (" + far + "," + across + ")))",
            reversed != 0,
            polygons[reversed],
            lines[reversed]);
    }
  }

  if (errors > 0)
    TEST_FAILED("Test failed with " + std::to_string(errors) + " errors");
  TEST_PASSED();
}

void polyclip_shape_rect_slivers()
{
  RandomSlivers::polygons(true, true);
  TEST_PASSED();
}

void polycut_shape_rect_slivers()
{
  RandomSlivers::polygons(false, true);
  TEST_PASSED();
}

// ----------------------------------------------------------------------

// Randomized test with polygons whose vertices are integers around the rectangle 0,0-10,10, so
// that rings often pass through the corners, touch the edges at vertices and run along the
// edges: convex polygons and star shaped polygons, as shells and as holes of a large shell,
// in both orientations.
//
// The reference is the area of the general GEOS overlay of the polygon with the rectangle
// given as an ordinary five point polygon: geos::operation::overlayng::OverlayNG::overlay
// with INTERSECTION for clipping and DIFFERENCE for cutting, which is what
// OGRGeometry::Intersection and OGRGeometry::Difference use. The GEOS rectangle clipper
// (RectangleIntersection, GEOSClipByRect) must not be used as the reference, since it
// originates from the rectangle clipping code of this library.

namespace RandomLattice
{
using RandomSlivers::Generator;
using RandomSlivers::Points;

double cross(const std::pair<double, double>& o,
             const std::pair<double, double>& a,
             const std::pair<double, double>& b)
{
  return (a.first - o.first) * (b.second - o.second) - (a.second - o.second) * (b.first - o.first);
}

Points random_points(Generator& gen, std::size_t count)
{
  Points pts;
  for (std::size_t i = 0; i < count; i++)
  {
    const double x = static_cast<double>(gen.pick(17)) - 3;
    const double y = static_cast<double>(gen.pick(17)) - 3;
    pts.emplace_back(x, y);
  }
  std::sort(pts.begin(), pts.end());
  pts.erase(std::unique(pts.begin(), pts.end()), pts.end());
  return pts;
}

// Convex hull of random points
Points make_convex(Generator& gen)
{
  const Points pts = random_points(gen, 3 + gen.pick(4));
  if (pts.size() < 3)
    return {};
  Points hull(2 * pts.size());
  std::size_t k = 0;
  for (std::size_t i = 0; i < pts.size(); i++)
  {
    while (k >= 2 && cross(hull[k - 2], hull[k - 1], pts[i]) <= 0)
      k--;
    hull[k++] = pts[i];
  }
  for (std::size_t i = pts.size() - 1, t = k + 1; i > 0; i--)
  {
    while (k >= t && cross(hull[k - 2], hull[k - 1], pts[i - 1]) <= 0)
      k--;
    hull[k++] = pts[i - 1];
  }
  hull.resize(k);
  if (hull.size() < 4)
    return {};
  return hull;
}

// Random points in the order of their direction from the centroid. Invalid ones are skipped.
Points make_star(Generator& gen)
{
  Points pts = random_points(gen, 3 + gen.pick(8));
  if (pts.size() < 3)
    return {};
  double cx = 0;
  double cy = 0;
  for (const auto& p : pts)
  {
    cx += p.first;
    cy += p.second;
  }
  cx /= pts.size();
  cy /= pts.size();
  std::sort(pts.begin(),
            pts.end(),
            [cx, cy](const std::pair<double, double>& a, const std::pair<double, double>& b)
            { return atan2(a.second - cy, a.first - cx) < atan2(b.second - cy, b.first - cx); });
  pts.push_back(pts.front());
  return pts;
}

void run(bool keep_inside, bool use_shape, double max_length = 0)
{
  using geos::operation::overlayng::OverlayNG;
  using RandomSlivers::area;
  using RandomSlivers::make_geos_ring;
  using RandomSlivers::make_ogr_ring;

  Fmi::Shape_sptr shape = std::make_shared<Fmi::Shape_rect>(0, 0, 10, 10);
  Fmi::Box box(0, 0, 10, 10, 10, 10);
  const Points shell = {{-20, -20}, {20, -20}, {20, 20}, {-20, 20}, {-20, -20}};
  const Points boxpts = {{0, 0}, {10, 0}, {10, 10}, {0, 10}, {0, 0}};

  auto factory = geos::geom::GeometryFactory::create();
  auto geosbox = factory->createPolygon(make_geos_ring(*factory, boxpts));

  Generator gen;
  int tested = 0;
  int errors = 0;

  for (int n = 0; n < 1500; n++)
  {
    const auto ring = (n % 2 == 0 ? make_convex(gen) : make_star(gen));
    if (ring.empty())
      continue;

    for (int hole = 0; hole < 2; hole++)
    {
      std::unique_ptr<geos::geom::Polygon> geospoly;
      if (hole != 0)
      {
        std::vector<std::unique_ptr<geos::geom::LinearRing>> holes;
        holes.push_back(make_geos_ring(*factory, ring));
        geospoly = factory->createPolygon(make_geos_ring(*factory, shell), std::move(holes));
      }
      else
        geospoly = factory->createPolygon(make_geos_ring(*factory, ring));

      if (!geospoly->isValid())
        continue;

      const double expected =
          OverlayNG::overlay(geospoly.get(),
                             geosbox.get(),
                             keep_inside ? OverlayNG::INTERSECTION : OverlayNG::DIFFERENCE)
              ->getArea();

      for (int reversed = 0; reversed < 2; reversed++)
      {
        OGRPolygon input;
        if (hole != 0)
          input.addRingDirectly(make_ogr_ring(shell, reversed));
        input.addRingDirectly(make_ogr_ring(ring, reversed));
        Fmi::OGR::normalizeWindingOrder(&input);

        ++tested;
        std::unique_ptr<OGRGeometry> output;
        if (use_shape)
          output.reset(keep_inside ? Fmi::OGR::polyclip(input, shape, max_length)
                                   : Fmi::OGR::polycut(input, shape, max_length));
        else
          output.reset(keep_inside ? Fmi::OGR::polyclip(input, box, max_length)
                                   : Fmi::OGR::polycut(input, box, max_length));

        const bool valid = (output->IsEmpty() != 0 || output->IsValid() != 0);
        if ((!valid || std::abs(area(*output) - expected) > 1e-9) && ++errors <= 5)
        {
          std::cerr << "\n\tinput   :\t" << Fmi::OGR::exportToWkt(input, 17)
                    << "\n\texpected area:\t" << expected << "\n\tresult area  :\t"
                    << area(*output) << (valid ? "" : " (invalid)") << "\n\tresult  :\t"
                    << Fmi::OGR::exportToWkt(*output, 17) << "\n";
        }
      }
    }
  }

  if (tested < 3000)
    TEST_FAILED("Only " + std::to_string(tested) + " valid random polygons");
  if (errors > 0)
    TEST_FAILED("Test failed with " + std::to_string(errors) + " errors out of " +
                std::to_string(tested));
}
}  // namespace RandomLattice

void polyclip_shape_rect_randomized()
{
  RandomLattice::run(true, true);
  TEST_PASSED();
}

void polycut_shape_rect_randomized()
{
  RandomLattice::run(false, true);
  TEST_PASSED();
}

// The same for a Box
void polyclip_lattice_randomized()
{
  RandomLattice::run(true, false);
  RandomLattice::run(true, false, 2.5);
  TEST_PASSED();
}

void polycut_lattice_randomized()
{
  RandomLattice::run(false, false);
  RandomLattice::run(false, false, 2.5);
  TEST_PASSED();
}

// The new edges along the rectangle are split by the maximum segment length
void polyclip_shape_rect_randomized_segmented()
{
  RandomLattice::run(true, true, 2.5);
  TEST_PASSED();
}

void polycut_shape_rect_randomized_segmented()
{
  RandomLattice::run(false, true, 2.5);
  TEST_PASSED();
}

// The world cut along a meridian with a maximum segment length, as is done for projections
// which are interrupted at the antimeridian. The strip cut out has practically no area.
void polycut_shape_rect_segmented()
{
  using namespace Fmi;

  for (double lon : {180.0, -180.0, 100.0})
    for (double max_length : {0.5, 60.0})
    {
      OGRGeometry* input = nullptr;
      const char* wkt = "POLYGON ((-180 -90,180 -90,180 90,-180 90,-180 -90))";
      if (OGRGeometryFactory::createFromWkt(wkt, nullptr, &input) != OGRERR_NONE)
        TEST_FAILED("Failed to parse the world");
      std::unique_ptr<OGRGeometry> in(input);

      Fmi::Shape_sptr shape = std::make_shared<Shape_rect>(lon - 1e-6, -90, lon + 1e-6, 90);
      std::unique_ptr<OGRGeometry> out(OGR::polycut(*in, shape, max_length));

      const double area = RandomSlivers::area(*out);
      if (std::abs(area - 64800) > 0.01)
        TEST_FAILED("The area of the world cut at longitude " + std::to_string(lon) +
                    " with maximum segment length " + std::to_string(max_length) + " is " +
                    std::to_string(area) + " instead of 64800");
      if (out->IsValid() == 0)
        TEST_FAILED("The world cut at longitude " + std::to_string(lon) + " is not valid");
    }
  TEST_PASSED();
}

// Holes and polygons which cover corners of the rectangle or pass through them. The areas are
// those of OGRGeometry::Difference and OGRGeometry::Intersection with the rectangle as an
// ordinary polygon (the general GEOS overlay, not the GEOS rectangle clipper).
void polycut_corners(bool use_shape)
{
  using namespace Fmi;

  Fmi::Shape_sptr shape = std::make_shared<Shape_rect>(0, 0, 10, 10);
  Fmi::Box box(0, 0, 10, 10, 10, 10);

  OGRPolygon rect;
  {
    auto* ring = new OGRLinearRing;
    ring->addPoint(0, 0);
    ring->addPoint(10, 0);
    ring->addPoint(10, 10);
    ring->addPoint(0, 10);
    ring->addPoint(0, 0);
    rect.addRingDirectly(ring);
  }

  // Input, area of the difference, area of the intersection
  struct Case
  {
    const char* wkt;
    double cut;
    double clip;
  };

  const Case tests[] = {
      // hole covers the two lower corners
      {"POLYGON ((-20 -20,20 -20,20 20,-20 20,-20 -20),(-1 5,-1 -1,11 -1,11 2,-1 5))", 1481, 65},
      // hole through the lower left corner and across the rectangle
      {"POLYGON ((-20 -20,20 -20,20 20,-20 20,-20 -20),(-2 2,5 9,12 7,0 0,-2 2))",
       1494.2619047619048,
       55.238095238095241},
      // hole along the right and bottom edges and across the rectangle, no vertex inside it
      {"POLYGON ((-20 -20,20 -20,20 20,-20 20,-20 -20),(-2 11,10 11,10 0,4 0,-2 11))",
       1486.3333333333333,
       14.666666666666666},
      // hole covers three corners
      {"POLYGON ((-20 -20,20 -20,20 20,-20 20,-20 -20),(-2 10,10 10,0 -2,-2 10))",
       1486.3333333333333,
       41.666666666666671},
      // polygon covers two corners and its edge passes through the other two
      {"POLYGON ((0 10,10 0,15 15,0 10))", 50, 50},
      // polygon touches a corner from the outside
      {"POLYGON ((10 10,15 12,12 15,10 10))", 10.5, 0}};

  for (const auto& test : tests)
  {
    OGRGeometry* input = nullptr;
    if (OGRGeometryFactory::createFromWkt(test.wkt, nullptr, &input) != OGRERR_NONE)
      TEST_FAILED(std::string("Failed to parse ") + test.wkt);
    std::unique_ptr<OGRGeometry> in(input);
    OGR::normalizeWindingOrder(in.get());

    // Make sure the listed areas are those of the general overlay
    std::unique_ptr<OGRGeometry> difference(in->Difference(&rect));
    std::unique_ptr<OGRGeometry> intersection(in->Intersection(&rect));
    if (std::abs(RandomSlivers::area(*difference) - test.cut) > 1e-9 ||
        std::abs(RandomSlivers::area(*intersection) - test.clip) > 1e-9)
      TEST_FAILED(std::string("Input ") + test.wkt + ": the reference areas are " +
                  std::to_string(RandomSlivers::area(*difference)) + " and " +
                  std::to_string(RandomSlivers::area(*intersection)));

    for (int clip = 0; clip < 2; clip++)
    {
      std::unique_ptr<OGRGeometry> out;
      if (use_shape)
        out.reset(clip != 0 ? OGR::polyclip(*in, shape) : OGR::polycut(*in, shape));
      else
        out.reset(clip != 0 ? OGR::polyclip(*in, box) : OGR::polycut(*in, box));
      const double expected = (clip != 0 ? test.clip : test.cut);
      const double area = RandomSlivers::area(*out);
      const char* name = (clip != 0 ? "polyclip " : "polycut ");
      if (std::abs(area - expected) > 1e-9)
        TEST_FAILED(std::string(name) + test.wkt + ": expected area " + std::to_string(expected) +
                    ", got " + std::to_string(area) + " for " + OGR::exportToWkt(*out));
      if (out->IsEmpty() == 0 && out->IsValid() == 0)
        TEST_FAILED(std::string(name) + test.wkt + ": invalid result " + OGR::exportToWkt(*out));
    }
  }
}

void polycut_shape_rect_corners()
{
  polycut_corners(true);
  TEST_PASSED();
}

void polycut_box_corners()
{
  polycut_corners(false);
  TEST_PASSED();
}

// ----------------------------------------------------------------------

void polyclip_case_hirlam()
{
  using namespace Fmi;
  using Fmi::Box;
  using OGR::exportToWkt;

  // Real test case when the second column from the left had NaN values at every second row.
  // The failing case *must* travel along the edge, and then touch it *twice*. Like a saw with
  // two corners at the left edge plus one flat edge.

  // HIRLAM left edge is at -33.5. Changing the value to -33 works, so test this demonstrates a
  // rounding issue in the algorithm.

  Box box(-33.5, 0, 100, 100, 100, 100);

  std::string wkt =
      "POLYGON ((-33.5 2.0,-32 2,-32 5,-33.5 5.0,-33 4,-33.5 4.0,-33 3,-33.5 3.0,-33.5 2.0))";
  std::string ok = "";

  OGRGeometry* input;

  try
  {
    auto err = OGRGeometryFactory::createFromWkt(wkt.c_str(), NULL, &input);
    if (err != OGRERR_NONE)
      TEST_FAILED("Failed to parse input " + wkt);
    Fmi::OGR::normalizeWindingOrder(input);
  }
  catch (...)
  {
    TEST_FAILED("Failed to parse WKT for testing: " + wkt);
  }

  auto* output = OGR::polyclip(*input, box);
  string ret = exportToWkt(*output);
  OGRGeometryFactory::destroyGeometry(input);

  if (!output->IsValid())
  {
    OGRGeometry* valid = output->MakeValid();
    std::string validstr;
    if (valid != nullptr)
      validstr = OGR::exportToWkt(*valid);
    OGRGeometryFactory::destroyGeometry(valid);
    TEST_FAILED("Failed\n\tInput   : " + wkt + "\n\tExpected: " + ok + "\n\tGot    : " + ret +
                "\n\tValid   : " + validstr);
  }

  OGRGeometryFactory::destroyGeometry(output);

  if (ret != wkt)
    TEST_FAILED("Failed\n\tExpected: " + wkt + "\n\tGot     : " + ret);

  TEST_PASSED();
}

// ----------------------------------------------------------------------

void linecut()
{
  using namespace Fmi;
  using Fmi::Box;
  using OGR::exportToWkt;

  Box box(0, 0, 10, 10, 10, 10);  // 0,0-->10,10 with irrelevant transformation sizes

  int ntests = 75;

  char* mytests[75][2] = {
      // inside
      {"LINESTRING (1 1,1 9,9 9,9 1)", "GEOMETRYCOLLECTION EMPTY"},
      // outside
      {"LINESTRING (-1 -9,-1 11,9 11)", "LINESTRING (-1 -9,-1 11,9 11)"},
      // go in from left
      {"LINESTRING (-1 5,5 5,9 9)", "LINESTRING (-1 5,0 5)"},
      // go out from right
      {"LINESTRING (5 5,8 5,12 5)", "LINESTRING (10 5,12 5)"},
      // go in and out
      {"LINESTRING (5 -1,5 5,1 2,-3 2,1 6)", "MULTILINESTRING ((5 -1,5 0),(0 2,-3 2,0 5))"},
      // go along left edge
      {"LINESTRING (0 3,0 5,0 7)", "GEOMETRYCOLLECTION EMPTY"},
      // go out from left edge
      {"LINESTRING (0 3,0 5,-1 7)", "LINESTRING (0 5,-1 7)"},
      // go in from left edge
      {"LINESTRING (0 3,0 5,2 7)", "GEOMETRYCOLLECTION EMPTY"},
      // triangle corner at bottom left corner
      {"LINESTRING (2 1,0 0,1 2)", "GEOMETRYCOLLECTION EMPTY"},
      // go from in to edge and back in
      {"LINESTRING (3 3,0 3,0 5,2 7)", "GEOMETRYCOLLECTION EMPTY"},
      // go from in to edge and then straight out
      {"LINESTRING (5 5,10 5,20 5)", "LINESTRING (10 5,20 5)"},
      // triangle corner at left edge
      {"LINESTRING (3 3,0 6,3 9)", "GEOMETRYCOLLECTION EMPTY"},

      // polygon completely inside
      {"POLYGON ((5 5,5 6,6 6,6 5,5 5))", "GEOMETRYCOLLECTION EMPTY"},
      // polygon completely outside
      {"POLYGON ((15 15,15 16,16 16,16 15,15 15))", "POLYGON ((15 15,16 15,16 16,15 16,15 15))"},
      // polygon surrounds the rectangle
      {"POLYGON ((-1 -1,-1 11,11 11,11 -1,-1 -1))", "POLYGON ((-1 -1,11 -1,11 11,-1 11,-1 -1))"},
      // polygon cuts the rectangle
      {"POLYGON ((-1 -1,-1 5,5 5,5 -1,-1 -1))", "LINESTRING (0 5,-1 5,-1 -1,5 -1,5 0)"},
      // polygon with hole cuts the rectangle
      {"POLYGON ((-2 -2,-2 5,5 5,5 -2,-2 -2), (3 3,4 4,4 2,3 3))",
       "LINESTRING (0 5,-2 5,-2 -2,5 -2,5 0)"},
      // rectangle cuts both the polygon and the hole
      {"POLYGON ((-2 -2,-2 5,5 5,5 -2,-2 -2), (-1 -1,3 1,3 3,-1 -1))",
       "MULTILINESTRING ((0 5,-2 5,-2 -2,5 -2,5 0),(1 0,-1 -1,0 0))"},
      // Triangle at two corners and one edge
      {
          "POLYGON ((0 0,5 10,10 0,0 0))",
          "GEOMETRYCOLLECTION EMPTY",
      },
      // Same triangle with another starting point
      {"POLYGON ((5 10,0 0,10 0,5 10))", "GEOMETRYCOLLECTION EMPTY"},
      // Triangle intersection at corner and edge
      {"POLYGON ((-5 -5,5 5,5 -5,-5 -5))", "LINESTRING (0 0,-5 -5,5 -5,5 0)"},
      // Triangle intersection at adjacent edges
      {"POLYGON ((-1 5,5 11,5 5,-1 5))", "MULTILINESTRING ((5 10,5 11,4 10),(0 6,-1 5,0 5))"},
      // One triangle intersection and one inside edge
      {"POLYGON ((-5 5,5 10,5 5,-5 5))", "LINESTRING (0.0 7.5,-5 5,0 5)"},
      // Triangle intersection at center and end of the same edge
      {"POLYGON ((-10 5,10 10,10 5,-10 5))", "LINESTRING (0.0 7.5,-10 5,0 5)"},
      // Two different edges clips
      {"POLYGON ((-5 5,15 15,15 5,-5 5))",
       "MULTILINESTRING ((10 5,15 5,15 15,5 10),(0.0 7.5,-5 5,0 5))"},
      // Inside triangle with all corners at edges
      {"POLYGON ((0 5,5 10,10 5,0 5))", "GEOMETRYCOLLECTION EMPTY"},
      // Inside triangle whose base is one of the edges
      {"POLYGON ((0 0,5 5,10 0,0 0))", "GEOMETRYCOLLECTION EMPTY"},
      // Triangle touching two corners on the outside
      {"POLYGON ((-5 5,5 15,15 5,-5 5))", "LINESTRING (10 5,15 5,5 15,-5 5,0 5)"},
      // Triangle with a diagonal and sharing two edges
      {"POLYGON ((0 0,10 10,10 0,0 0))", "GEOMETRYCOLLECTION EMPTY"},
      // Triangle exits edge at a corner
      {"POLYGON ((-5 0,5 10,5 0,-5 0))", "LINESTRING (0 5,-5 0,0 0)"},
      // Triangle enters edge at a corner
      {"POLYGON ((-5 10,5 10,0 0,-5 10))", "LINESTRING (0 10,-5 10,0 0)"},
      // Triangle enters and exits the same edge
      {"POLYGON ((-5 0,5 10,15 0,-5 0))", "MULTILINESTRING ((10 0,15 0,10 5),(0 5,-5 0,0 0))"},
      // Triangle enters at a corner and exits at another
      {"POLYGON ((-5 -5,15 15,15 -5,-5 -5))", "LINESTRING (0 0,-5 -5,15 -5,15 15,10 10)"},
      // From outside to nearest edge etc
      {"POLYGON ((-5 -5,0 5,5 0,-5 -5))", "LINESTRING (0 5,-5 -5,5 0)"},
      // From outside to opposite edge etc
      {"POLYGON ((-10 5,10 5,0 -5,-10 5))", "LINESTRING (0 5,-10 5,0 -5,5 0)"},

      // Drew all combinations I could imagine on paper, and added the following.

      // All triangles fully inside
      {"POLYGON ((0 0,0 10,10 10,0 0))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 5,0 10,10 10,0 5))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 10,10 10,5 0,0 10))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 10,10 10,5 5,0 10))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 10,5 10,0 5,0 10))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 10,10 5,0 5,0 10))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 10,10 0,0 5,0 10))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 10,5 0,0 5,0 10))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 10,5 5,0 5,0 10))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 10,7 7,3 3,0 10))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 10,5 5,5 0,0 10))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 10,10 5,5 0,0 10))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((2 5,5 7,7 5,2 5))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((2 5,5 10,7 5,2 5))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 5,5 10,5 5,0 5))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 5,5 10,10 5,0 5))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 5,5 7,10 5,0 5))", "GEOMETRYCOLLECTION EMPTY"},

      // No points inside, one intersection
      {"POLYGON ((-5 10,0 15,0 10,-5 10))", "POLYGON ((-5 10,0 10,0 15,-5 10))"},
      {"POLYGON ((-5 10,0 5,-5 0,-5 10))", "POLYGON ((-5 0,0 5,-5 10,-5 0))"},
      // No points inside, two intersections
      {"POLYGON ((-5 5,0 10,0 0,-5 5))", "LINESTRING (0 10,-5 5,0 0)"},
      {"POLYGON ((-5 5,0 10,0 5,-5 5))", "LINESTRING (0 10,-5 5,0 5)"},
      {"POLYGON ((-5 5,0 7,0 3,-5 5))", "LINESTRING (0 7,-5 5,0 3)"},
      // One point inside
      {
          "POLYGON ((5 5,-5 0,-5 10,5 5))",
          "LINESTRING (0.0 7.5,-5 10,-5 0,0.0 2.5)",
      },
      {"POLYGON ((5 0,-5 0,-5 10,5 0))", "LINESTRING (0 5,-5 10,-5 0,0 0)"},
      {"POLYGON ((10 0,-10 0,-10 10,10 0))", "LINESTRING (0 5,-10 10,-10 0,0 0)"},
      {"POLYGON ((5 0,-5 5,-5 10,5 0))", "LINESTRING (0 5,-5 10,-5 5,0.0 2.5)"},
      {"POLYGON ((10 5,-10 0,-10 10,10 5))", "LINESTRING (0.0 7.5,-10 10,-10 0,0.0 2.5)"},
      {"POLYGON ((10 10,-10 0,-10 5,10 10))", "LINESTRING (0.0 7.5,-10 5,-10 0,0 5)"},
      {"POLYGON ((5 5,-5 -5,-5 15,5 5))", "LINESTRING (0 10,-5 15,-5 -5,0 0)"},
      {"POLYGON ((10 5,-10 -5,-10 15,10 5))", "LINESTRING (0 10,-10 15,-10 -5,0 0)"},
      {
          "POLYGON ((5 0,-5 0,-5 20,5 0))",
          "LINESTRING (0 10,-5 20,-5 0,0 0)",
      },
      {"POLYGON ((10 0,-10 0,-10 20,10 0))", "LINESTRING (0 10,-10 20,-10 0,0 0)"},
      {
          "POLYGON ((5 5,-10 5,0 15,5 5))",
          "LINESTRING (2.5 10.0,0 15,-10 5,0 5)",
      },
      {"POLYGON ((5 5,-5 -5,0 15,5 5))", "LINESTRING (2.5 10.0,0 15,-5 -5,0 0)"},
      {
          "POLYGON ((5 5,-15 -20,-15 30,5 5))",
          "LINESTRING (1 10,-15 30,-15 -20,1 0)",
      },
      // Two points inside
      {"POLYGON ((5 7,5 3,-5 5,5 7))", "LINESTRING (0 6,-5 5,0 4)"},
      {"POLYGON ((5 7,5 3,-5 13,5 7))", "LINESTRING (0 10,-5 13,0 8)"},
      {"POLYGON ((6 6,4 4,-4 14,6 6))", "LINESTRING (1 10,-4 14,0 9)"},

      // Polygon with hole which surrounds the rectangle
      {"POLYGON ((-2 -2,-2 12,12 12,12 -2,-2 -2),(-1 -1,11 -1,11 11,-1 11,-1 -1))",
       "POLYGON ((-2 -2,12 -2,12 12,-2 12,-2 -2),(-1 -1,-1 11,11 11,11 -1,-1 -1))"},
      // Polygon surrounding the rect, but with a hole inside the rect
      {"POLYGON ((-2 -2,-2 12,12 12,12 -2,-2 -2),(1 1,9 1,9 9,1 9,1 1))",
       "POLYGON ((-2 -2,12 -2,12 12,-2 12,-2 -2))"}

  };

  int errors = 0;
  for (int test = 0; test < ntests; ++test)
  {
    OGRGeometry* input;
    OGRGeometry* output;

    const char* wkt = mytests[test][0];
    string ok = mytests[test][1];

    try
    {
      auto err = OGRGeometryFactory::createFromWkt(wkt, NULL, &input);
      if (err != OGRERR_NONE)
        TEST_FAILED("Failed to parse input " + std::string(wkt));
      Fmi::OGR::normalizeWindingOrder(input);
    }
    catch (...)
    {
      TEST_FAILED("Failed to parse WKT for testing: " + std::string(mytests[test][0]));
    }
    output = OGR::linecut(*input, box);
    string ret = exportToWkt(*output);
    OGRGeometryFactory::destroyGeometry(input);

    if (!output->IsValid())
    {
      OGRGeometry* valid = output->MakeValid();
      std::string validstr;
      if (valid != nullptr)
        validstr = OGR::exportToWkt(*valid);
      OGRGeometryFactory::destroyGeometry(output);
      OGRGeometryFactory::destroyGeometry(valid);

      ++errors;
      cerr << "Test " << test;
      cerr << "\n\tinput   :\t" << mytests[test][0] << "\n\texpected:\t" << ok << "\n\tresult  :\t"
           << ret << "\n\tvalid   :\t" << validstr << "\n";
    }
    else
    {
      OGRGeometryFactory::destroyGeometry(output);
      if (ret != ok)
      {
        ++errors;
        cerr << "Test " << test;
        cerr << "\n\tinput   :\t" << mytests[test][0] << "\n\texpected:\t" << ok
             << "\n\tresult  :\t" << ret << "\n";
      }
    }
  }

  if (errors > 0)
  {
    TEST_FAILED("Test failed with " + std::to_string(errors) + " errors");
  }

  TEST_PASSED();
}

// ----------------------------------------------------------------------

void polycut()
{
  using namespace Fmi;
  using Fmi::Box;
  using OGR::exportToWkt;

  Box box(0, 0, 10, 10, 10, 10);  // 0,0-->10,10 with irrelevant transformation sizes

  int ntests = 69;
  char* mytests[69][2] = {
      // inside
      {"LINESTRING (1 1,1 9,9 9,9 1)", "GEOMETRYCOLLECTION EMPTY"},
      // outside
      {"LINESTRING (-1 -9,-1 11,9 11)", "LINESTRING (-1 -9,-1 11,9 11)"},
      // go in from left
      {"LINESTRING (-1 5,5 5,9 9)", "LINESTRING (-1 5,0 5)"},
      // go out from right
      {"LINESTRING (5 5,8 5,12 5)", "LINESTRING (10 5,12 5)"},
      // go in and out
      {"LINESTRING (5 -1,5 5,1 2,-3 2,1 6)", "MULTILINESTRING ((5 -1,5 0),(0 2,-3 2,0 5))"},
      // go along left edge
      {"LINESTRING (0 3,0 5,0 7)", "GEOMETRYCOLLECTION EMPTY"},
      // go out from left edge
      {"LINESTRING (0 3,0 5,-1 7)", "LINESTRING (0 5,-1 7)"},
      // go in from left edge
      {"LINESTRING (0 3,0 5,2 7)", "GEOMETRYCOLLECTION EMPTY"},
      // triangle corner at bottom left corner
      {"LINESTRING (2 1,0 0,1 2)", "GEOMETRYCOLLECTION EMPTY"},
      // go from in to edge and back in
      {"LINESTRING (3 3,0 3,0 5,2 7)", "GEOMETRYCOLLECTION EMPTY"},
      // go from in to edge and then straight out
      {"LINESTRING (5 5,10 5,20 5)", "LINESTRING (10 5,20 5)"},
      // triangle corner at left edge
      {"LINESTRING (3 3,0 6,3 9)", "GEOMETRYCOLLECTION EMPTY"},

      // polygon completely inside
      {"POLYGON ((5 5,5 6,6 6,6 5,5 5))", "GEOMETRYCOLLECTION EMPTY"},
      // polygon completely outside
      {"POLYGON ((15 15,15 16,16 16,16 15,15 15))", "POLYGON ((15 15,16 15,16 16,15 16,15 15))"},
      // polygon surrounds the rectangle
      {"POLYGON ((-1 -1,-1 11,11 11,11 -1,-1 -1))",
       "POLYGON ((-1 -1,11 -1,11 11,-1 11,-1 -1),(0 0,0 10,10 10,10 0,0 0))"},
      // polygon cuts the rectangle
      {"POLYGON ((-1 -1,-1 5,5 5,5 -1,-1 -1))", "POLYGON ((-1 -1,5 -1,5 0,0 0,0 5,-1 5,-1 -1))"},
      // polygon with hole cuts the rectangle
      {"POLYGON ((-2 -2,-2 5,5 5,5 -2,-2 -2), (3 3,4 4,4 2,3 3))",
       "POLYGON ((-2 -2,5 -2,5 0,0 0,0 5,-2 5,-2 -2))"},
      // rectangle cuts both the polygon and the hole
      {"POLYGON ((-2 -2,-2 5,5 5,5 -2,-2 -2), (-1 -1,3 1,3 3,-1 -1))",
       "POLYGON ((-2 -2,5 -2,5 0,1 0,-1 -1,0 0,0 5,-2 5,-2 -2))"},
      // Triangle at two corners and one edge
      {
          "POLYGON ((0 0,5 10,10 0,0 0))",
          "GEOMETRYCOLLECTION EMPTY",
      },
      // Same triangle with another starting point
      {
          "POLYGON ((5 10,10 0,0 0,5 10))",
          "GEOMETRYCOLLECTION EMPTY",
      },
      // Triangle intersection at corner and edge
      {"POLYGON ((-5 -5,5 5,5 -5,-5 -5))", "POLYGON ((-5 -5,5 -5,5 0,0 0,-5 -5))"},
      // All triangles fully inside
      {"POLYGON ((0 0,0 10,10 10,0 0))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 5,0 10,10 10,0 5))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 10,10 10,5 0,0 10))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 10,10 10,5 5,0 10))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 10,5 10,0 5,0 10))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 10,10 5,0 5,0 10))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 10,10 0,0 5,0 10))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 10,5 0,0 5,0 10))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 10,5 5,0 5,0 10))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 10,7 7,3 3,0 10))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 10,5 5,5 0,0 10))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 10,10 5,5 0,0 10))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((2 5,5 7,7 5,2 5))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((2 5,5 10,7 5,2 5))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 5,5 10,5 5,0 5))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 5,5 10,10 5,0 5))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 5,5 7,10 5,0 5))", "GEOMETRYCOLLECTION EMPTY"},

      // No points inside, one intersection
      {"POLYGON ((-5 10,0 15,0 10,-5 10))", "POLYGON ((-5 10,0 10,0 15,-5 10))"},
      {"POLYGON ((-5 10,0 5,-5 0,-5 10))", "POLYGON ((-5 0,0 5,-5 10,-5 0))"},
      // No points inside, two intersections
      {"POLYGON ((-5 5,0 10,0 0,-5 5))", "POLYGON ((-5 5,0 0,0 10,-5 5))"},
      {"POLYGON ((-5 5,0 10,0 5,-5 5))", "POLYGON ((-5 5,0 5,0 10,-5 5))"},
      {"POLYGON ((-5 5,0 7,0 3,-5 5))", "POLYGON ((-5 5,0 3,0 7,-5 5))"},
      // One point inside
      {"POLYGON ((5 5,-5 0,-5 10,5 5))", "POLYGON ((-5 0,0.0 2.5,0.0 7.5,-5 10,-5 0))"},
      {"POLYGON ((5 0,-5 0,-5 10,5 0))", "POLYGON ((-5 0,0 0,0 5,-5 10,-5 0))"},
      {"POLYGON ((10 0,-10 0,-10 10,10 0))", "POLYGON ((-10 0,0 0,0 5,-10 10,-10 0))"},
      {"POLYGON ((5 0,-5 5,-5 10,5 0))", "POLYGON ((-5 5,0.0 2.5,0 5,-5 10,-5 5))"},
      {"POLYGON ((10 5,-10 0,-10 10,10 5))", "POLYGON ((-10 0,0.0 2.5,0.0 7.5,-10 10,-10 0))"},
      {"POLYGON ((10 10,-10 0,-10 5,10 10))", "POLYGON ((-10 0,0 5,0.0 7.5,-10 5,-10 0))"},
      {"POLYGON ((5 5,-5 -5,-5 15,5 5))", "POLYGON ((-5 -5,0 0,0 10,-5 15,-5 -5))"},
      {"POLYGON ((10 5,-10 -5,-10 15,10 5))", "POLYGON ((-10 -5,0 0,0 10,-10 15,-10 -5))"},
      {"POLYGON ((5 0,-5 0,-5 20,5 0))", "POLYGON ((-5 0,0 0,0 10,-5 20,-5 0))"},
      {"POLYGON ((10 0,-10 0,-10 20,10 0))", "POLYGON ((-10 0,0 0,0 10,-10 20,-10 0))"},
      {"POLYGON ((5 5,-10 5,0 15,5 5))", "POLYGON ((-10 5,0 5,0 10,2.5 10.0,0 15,-10 5))"},
      {"POLYGON ((5 5,-5 -5,0 15,5 5))", "POLYGON ((-5 -5,0 0,0 10,2.5 10.0,0 15,-5 -5))"},
      {"POLYGON ((5 5,-15 -20,-15 30,5 5))",
       "POLYGON ((-15 -20,1 0,0 0,0 10,1 10,-15 30,-15 -20))"},  //
      // Two points inside
      {"POLYGON ((5 7,5 3,-5 5,5 7))", "POLYGON ((-5 5,0 4,0 6,-5 5))"},
      {"POLYGON ((5 7,5 3,-5 13,5 7))", "POLYGON ((-5 13,0 8,0 10,-5 13))"},
      {"POLYGON ((6 6,4 4,-4 14,6 6))", "POLYGON ((-4 14,0 9,0 10,1 10,-4 14))"},

      // Polygon with hole which surrounds the rectangle
      {"POLYGON ((-2 -2,-2 12,12 12,12 -2,-2 -2),(-1 -1,11 -1,11 11,-1 11,-1 -1))",
       "POLYGON ((-2 -2,12 -2,12 12,-2 12,-2 -2),(-1 -1,-1 11,11 11,11 -1,-1 -1))"},
      // Polygon surrounding the rect, but with a hole inside the rect
      {"POLYGON ((-2 -2,-2 12,12 12,12 -2,-2 -2),(1 1,9 1,9 9,1 9,1 1))",
       "POLYGON ((-2 -2,12 -2,12 12,-2 12,-2 -2),(0 0,0 10,10 10,10 0,0 0))"},
      // Polygon with hole cut at the right corner
      {"POLYGON ((5 5,15 5,15 -5,5 -5,5 5),(8 1,8 -1,9 -1,9 1,8 1))",
       "POLYGON ((5 -5,15 -5,15 5,10 5,10 0,9 0,9 -1,8 -1,8 0,5 0,5 -5))"},
      // Polygon going around a corner
      {"POLYGON ((-6 5,5 5,5 -6,-6 5))", "POLYGON ((-6 5,5 -6,5 0,0 0,0 5,-6 5))"},
      // Hole in a corner
      {"POLYGON ((-15 -15,-15 15,15 15,15 -15,-15 -15),(-5 5,-5 -5,5 -5,5 5,-5 5))",
       "POLYGON ((-15 -15,15 -15,15 15,-15 15,-15 -15),(-5 -5,-5 5,0 5,0 10,10 10,10 0,5 0,5 -5,-5 "
       "-5))"},
      // Hole going around a corner
      {"POLYGON ((-15 -15,-15 15,15 15,15 -15,-15 -15),(-6 5,5 -6,5 5,-6 5))",
       "POLYGON ((-15 -15,15 -15,15 15,-15 15,-15 -15),(-6 5,0 5,0 10,10 10,10 0,5 0,5 -6,-6 5))"},
      // Surround the rectangle, hole outside rectangle
      {"POLYGON ((-15 -15,-15 15,15 15,15 -15,-15 -15),(-5 5,-6 5,-6 6,-5 6,-5 5))",
       "POLYGON ((-15 -15,15 -15,15 15,-15 15,-15 -15),(-6 5,-6 6,-5 6,-5 5,-6 5),(0 0,0 10,10 "
       "10,10 0,0 0))"},
      // Surround the rectangle, hole outside rectangle but shares edge
      {"POLYGON ((-15 -15,-15 15,15 15,15 -15,-15 -15),(-1 5,0 5,0 6,-1 6,-1 5))",
       "POLYGON ((-15 -15,15 -15,15 15,-15 15,-15 -15),(-1 5,-1 6,0 6,0 10,10 10,10 0,0 0,0 5,-1 "
       "5))"},

      // Polygon with hole, box intersects both
      {"POLYGON ((-5 1,-5 9,5 9,5 1,-5 1),(-4 8,-4 2,4 2,4 8,-4 8)))",
       "POLYGON ((-5 1,0 1,0 2,-4 2,-4 8,0 8,0 9,-5 9,-5 1))"},
      // Polygon with hole, box intersects both - variant 2
      {"POLYGON ((-15 1,-15 15,15 15,15 1,-15 1),(-1 3,-1 2,1 2,1 3,-1 3))",
       "POLYGON ((-15 1,0 1,0 2,-1 2,-1 3,0 3,0 10,10 10,10 1,15 1,15 15,-15 15,-15 1))"}};

  int errors = 0;
  for (int test = 0; test < ntests; ++test)
  {
    OGRGeometry* input;
    OGRGeometry* output;

    const char* wkt = mytests[test][0];
    string ok = mytests[test][1];

    try
    {
      auto err = OGRGeometryFactory::createFromWkt(wkt, NULL, &input);
      if (err != OGRERR_NONE)
        TEST_FAILED("Failed to parse input " + std::string(wkt));
      Fmi::OGR::normalizeWindingOrder(input);
    }
    catch (...)
    {
      TEST_FAILED("Failed to parse WKT for testing: " + std::string(mytests[test][0]));
    }
    output = OGR::polycut(*input, box);
    string ret = exportToWkt(*output);

    if (!output->IsValid())
    {
      OGRGeometry* valid = output->MakeValid();
      std::string validstr;
      if (valid != nullptr)
        validstr = OGR::exportToWkt(*valid);
      OGRGeometryFactory::destroyGeometry(output);
      OGRGeometryFactory::destroyGeometry(valid);

      ++errors;
      cerr << "Test " << test;
      cerr << "\n\tinput   :\t" << exportToWkt(*input) << "\n\texpected:\t" << ok
           << "\n\tresult  :\t" << ret << "\n\tvalid   :\t" << validstr << "\n";
    }
    else
    {
      OGRGeometryFactory::destroyGeometry(output);
      if (ret != ok)
      {
        ++errors;
        cerr << "Test " << test;
        cerr << "\n\tinput   :\t" << mytests[test][0] << "\n\texpected:\t" << ok
             << "\n\tresult  :\t" << ret << "\n";
      }
    }
    OGRGeometryFactory::destroyGeometry(input);
  }

  if (errors > 0)
  {
    TEST_FAILED("Test failed with " + std::to_string(errors) + " errors");
  }

  TEST_PASSED();
}

// ----------------------------------------------------------------------

void linecut_shape_rect()
{
  using namespace Fmi;
  using OGR::exportToWkt;

  Fmi::Shape_sptr shape = std::make_shared<Shape_rect>(0, 0, 10, 10);

  int ntests = 75;

  char* mytests[75][2] = {
      // inside
      {"LINESTRING (1 1,1 9,9 9,9 1)", "GEOMETRYCOLLECTION EMPTY"},
      // outside
      {"LINESTRING (-1 -9,-1 11,9 11)", "LINESTRING (-1 -9,-1 11,9 11)"},
      // go in from left
      {"LINESTRING (-1 5,5 5,9 9)", "LINESTRING (-1 5,0 5)"},
      // go out from right
      {"LINESTRING (5 5,8 5,12 5)", "LINESTRING (10 5,12 5)"},
      // go in and out
      {"LINESTRING (5 -1,5 5,1 2,-3 2,1 6)", "MULTILINESTRING ((5 -1,5 0),(0 2,-3 2,0 5))"},
      // go along left edge
      {"LINESTRING (0 3,0 5,0 7)", "GEOMETRYCOLLECTION EMPTY"},
      // go out from left edge
      {"LINESTRING (0 3,0 5,-1 7)", "LINESTRING (0 5,-1 7)"},
      // go in from left edge
      {"LINESTRING (0 3,0 5,2 7)", "GEOMETRYCOLLECTION EMPTY"},
      // triangle corner at bottom left corner
      {"LINESTRING (2 1,0 0,1 2)", "GEOMETRYCOLLECTION EMPTY"},
      // go from in to edge and back in
      {"LINESTRING (3 3,0 3,0 5,2 7)", "GEOMETRYCOLLECTION EMPTY"},
      // go from in to edge and then straight out
      {"LINESTRING (5 5,10 5,20 5)", "LINESTRING (10 5,20 5)"},
      // triangle corner at left edge
      {"LINESTRING (3 3,0 6,3 9)", "GEOMETRYCOLLECTION EMPTY"},

      // polygon completely inside
      {"POLYGON ((5 5,5 6,6 6,6 5,5 5))", "GEOMETRYCOLLECTION EMPTY"},
      // polygon completely outside
      {"POLYGON ((15 15,15 16,16 16,16 15,15 15))", "POLYGON ((15 15,16 15,16 16,15 16,15 15))"},
      // polygon surrounds the rectangle
      {"POLYGON ((-1 -1,-1 11,11 11,11 -1,-1 -1))", "POLYGON ((-1 -1,-1 11,11 11,11 -1,-1 -1))"},
      // polygon cuts the rectangle
      {"POLYGON ((-1 -1,-1 5,5 5,5 -1,-1 -1))", "LINESTRING (0 5,-1 5,-1 -1,5 -1,5 0)"},
      // polygon with hole cuts the rectangle
      {"POLYGON ((-2 -2,-2 5,5 5,5 -2,-2 -2), (3 3,4 4,4 2,3 3))",
       "LINESTRING (0 5,-2 5,-2 -2,5 -2,5 0)"},
      // rectangle cuts both the polygon and the hole
      {"POLYGON ((-2 -2,-2 5,5 5,5 -2,-2 -2), (-1 -1,3 1,3 3,-1 -1))",
       "MULTILINESTRING ((0 5,-2 5,-2 -2,5 -2,5 0),(1 0,-1 -1,0 0))"},
      // Triangle at two corners and one edge
      {
          "POLYGON ((0 0,5 10,10 0,0 0))",
          "GEOMETRYCOLLECTION EMPTY",
      },
      // Same triangle with another starting point
      {"POLYGON ((5 10,0 0,10 0,5 10))", "GEOMETRYCOLLECTION EMPTY"},
      // Triangle intersection at corner and edge
      {"POLYGON ((-5 -5,5 5,5 -5,-5 -5))", "LINESTRING (0 0,-5 -5,5 -5,5 0)"},
      // Triangle intersection at adjacent edges
      {"POLYGON ((-1 5,5 11,5 5,-1 5))", "MULTILINESTRING ((5 10,5 11,4 10),(0 6,-1 5,0 5))"},
      // One triangle intersection and one inside edge
      {"POLYGON ((-5 5,5 10,5 5,-5 5))", "LINESTRING (0.0 7.5,-5 5,0 5)"},
      // Triangle intersection at center and end of the same edge
      {"POLYGON ((-10 5,10 10,10 5,-10 5))", "LINESTRING (0.0 7.5,-10 5,0 5)"},
      // Two different edges clips
      {"POLYGON ((-5 5,15 15,15 5,-5 5))",
       "MULTILINESTRING ((10 5,15 5,15 15,5 10),(0.0 7.5,-5 5,0 5))"},
      // Inside triangle with all corners at edges
      {"POLYGON ((0 5,5 10,10 5,0 5))", "GEOMETRYCOLLECTION EMPTY"},
      // Inside triangle whose base is one of the edges
      {"POLYGON ((0 0,5 5,10 0,0 0))", "GEOMETRYCOLLECTION EMPTY"},
      // Triangle touching two corners on the outside
      {"POLYGON ((-5 5,5 15,15 5,-5 5))", "LINESTRING (10 5,15 5,5 15,-5 5,0 5)"},
      // Triangle with a diagonal and sharing two edges
      {"POLYGON ((0 0,10 10,10 0,0 0))", "GEOMETRYCOLLECTION EMPTY"},
      // Triangle exits edge at a corner
      {"POLYGON ((-5 0,5 10,5 0,-5 0))", "LINESTRING (0 5,-5 0,0 0)"},
      // Triangle enters edge at a corner
      {"POLYGON ((-5 10,5 10,0 0,-5 10))", "LINESTRING (0 10,-5 10,0 0)"},
      // Triangle enters and exits the same edge
      {"POLYGON ((-5 0,5 10,15 0,-5 0))", "MULTILINESTRING ((10 0,15 0,10 5),(0 5,-5 0,0 0))"},
      // Triangle enters at a corner and exits at another
      {"POLYGON ((-5 -5,15 15,15 -5,-5 -5))", "LINESTRING (0 0,-5 -5,15 -5,15 15,10 10)"},
      // From outside to nearest edge etc
      {"POLYGON ((-5 -5,0 5,5 0,-5 -5))", "LINESTRING (0 5,-5 -5,5 0)"},
      // From outside to opposite edge etc
      {"POLYGON ((-10 5,10 5,0 -5,-10 5))", "LINESTRING (0 5,-10 5,0 -5,5 0)"},

      // Drew all combinations I could imagine on paper, and added the following.

      // All triangles fully inside
      {"POLYGON ((0 0,0 10,10 10,0 0))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 5,0 10,10 10,0 5))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 10,10 10,5 0,0 10))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 10,10 10,5 5,0 10))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 10,5 10,0 5,0 10))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 10,10 5,0 5,0 10))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 10,10 0,0 5,0 10))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 10,5 0,0 5,0 10))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 10,5 5,0 5,0 10))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 10,7 7,3 3,0 10))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 10,5 5,5 0,0 10))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 10,10 5,5 0,0 10))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((2 5,5 7,7 5,2 5))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((2 5,5 10,7 5,2 5))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 5,5 10,5 5,0 5))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 5,5 10,10 5,0 5))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 5,5 7,10 5,0 5))", "GEOMETRYCOLLECTION EMPTY"},

      // No points inside, one intersection
      {"POLYGON ((-5 10,0 15,0 10,-5 10))", "POLYGON ((-5 10,0 15,0 10,-5 10))"},
      {"POLYGON ((-5 10,0 5,-5 0,-5 10))", "POLYGON ((-5 0,-5 10,0 5,-5 0))"},
      // No points inside, two intersections
      {"POLYGON ((-5 5,0 10,0 0,-5 5))", "LINESTRING (0 10,-5 5,0 0)"},
      {"POLYGON ((-5 5,0 10,0 5,-5 5))", "LINESTRING (0 10,-5 5,0 5)"},
      {"POLYGON ((-5 5,0 7,0 3,-5 5))", "LINESTRING (0 7,-5 5,0 3)"},
      // One point inside
      {
          "POLYGON ((5 5,-5 0,-5 10,5 5))",
          "LINESTRING (0.0 7.5,-5 10,-5 0,0.0 2.5)",
      },
      {"POLYGON ((5 0,-5 0,-5 10,5 0))", "LINESTRING (0 5,-5 10,-5 0,0 0)"},
      {"POLYGON ((10 0,-10 0,-10 10,10 0))", "LINESTRING (0 5,-10 10,-10 0,0 0)"},
      {"POLYGON ((5 0,-5 5,-5 10,5 0))", "LINESTRING (0 5,-5 10,-5 5,0.0 2.5)"},
      {"POLYGON ((10 5,-10 0,-10 10,10 5))", "LINESTRING (0.0 7.5,-10 10,-10 0,0.0 2.5)"},
      {"POLYGON ((10 10,-10 0,-10 5,10 10))", "LINESTRING (0.0 7.5,-10 5,-10 0,0 5)"},
      {"POLYGON ((5 5,-5 -5,-5 15,5 5))", "LINESTRING (0 10,-5 15,-5 -5,0 0)"},
      {"POLYGON ((10 5,-10 -5,-10 15,10 5))", "LINESTRING (0 10,-10 15,-10 -5,0 0)"},
      {
          "POLYGON ((5 0,-5 0,-5 20,5 0))",
          "LINESTRING (0 10,-5 20,-5 0,0 0)",
      },
      {"POLYGON ((10 0,-10 0,-10 20,10 0))", "LINESTRING (0 10,-10 20,-10 0,0 0)"},
      {
          "POLYGON ((5 5,-10 5,0 15,5 5))",
          "LINESTRING (2.5 10.0,0 15,-10 5,0 5)",
      },
      {"POLYGON ((5 5,-5 -5,0 15,5 5))", "LINESTRING (2.5 10.0,0 15,-5 -5,0 0)"},
      {
          "POLYGON ((5 5,-15 -20,-15 30,5 5))",
          "LINESTRING (1 10,-15 30,-15 -20,1 0)",
      },
      // Two points inside
      {"POLYGON ((5 7,5 3,-5 5,5 7))", "LINESTRING (0 6,-5 5,0 4)"},
      {"POLYGON ((5 7,5 3,-5 13,5 7))", "LINESTRING (0 10,-5 13,0 8)"},
      {"POLYGON ((6 6,4 4,-4 14,6 6))", "LINESTRING (1 10,-4 14,0 9)"},

      // Polygon with hole which surrounds the rectangle
      {"POLYGON ((-2 -2,-2 12,12 12,12 -2,-2 -2),(-1 -1,11 -1,11 11,-1 11,-1 -1))",
       "POLYGON ((-2 -2,12 -2,12 12,-2 12,-2 -2),(-1 -1,-1 11,11 11,11 -1,-1 -1))"},
      // Polygon surrounding the rect, but with a hole inside the rect
      {"POLYGON ((-2 -2,-2 12,12 12,12 -2,-2 -2),(1 1,9 1,9 9,1 9,1 1))",
       "POLYGON ((-2 -2,-2 12,12 12,12 -2,-2 -2))"}

  };

  int errors = 0;
  for (int test = 0; test < ntests; ++test)
  {
    OGRGeometry* input;
    OGRGeometry* output;

    const char* wkt = mytests[test][0];
    string ok = mytests[test][1];

    try
    {
      auto err = OGRGeometryFactory::createFromWkt(wkt, NULL, &input);
      if (err != OGRERR_NONE)
        TEST_FAILED("Failed to parse input " + std::string(wkt));
      Fmi::OGR::normalizeWindingOrder(input);
    }
    catch (...)
    {
      TEST_FAILED("Failed to parse WKT for testing: " + std::string(mytests[test][0]));
    }
    output = OGR::linecut(*input, shape);
    string ret = exportToWkt(*output);
    OGRGeometryFactory::destroyGeometry(input);

    if (!output->IsValid())
    {
      OGRGeometry* valid = output->MakeValid();
      std::string validstr;
      if (valid != nullptr)
        validstr = OGR::exportToWkt(*valid);
      OGRGeometryFactory::destroyGeometry(output);
      OGRGeometryFactory::destroyGeometry(valid);

      ++errors;
      cerr << "Test " << test;
      cerr << "\n\tinput   :\t" << mytests[test][0] << "\n\texpected:\t" << ok << "\n\tresult  :\t"
           << ret << "\n\tvalid   :\t" << validstr << "\n";
    }
    else
    {
      OGRGeometryFactory::destroyGeometry(output);
      if (ret != ok)
      {
        ++errors;
        cerr << "Test " << test;
        cerr << "\n\tinput   :\t" << mytests[test][0] << "\n\texpected:\t" << ok
             << "\n\tresult  :\t" << ret << "\n";
      }
    }
  }

  if (errors > 0)
  {
    TEST_FAILED("Test failed with " + std::to_string(errors) + " errors");
  }

  TEST_PASSED();
}

// ----------------------------------------------------------------------

void polycut_shape_rect()
{
  using namespace Fmi;
  using OGR::exportToWkt;

  Fmi::Shape_sptr shape = std::make_shared<Shape_rect>(0, 0, 10, 10);

  int ntests = 69;
  char* mytests[69][2] = {
      // inside
      {"LINESTRING (1 1,1 9,9 9,9 1)", "GEOMETRYCOLLECTION EMPTY"},
      // outside
      {"LINESTRING (-1 -9,-1 11,9 11)", "LINESTRING (-1 -9,-1 11,9 11)"},
      // go in from left
      {"LINESTRING (-1 5,5 5,9 9)", "LINESTRING (-1 5,0 5)"},
      // go out from right
      {"LINESTRING (5 5,8 5,12 5)", "LINESTRING (10 5,12 5)"},
      // go in and out
      {"LINESTRING (5 -1,5 5,1 2,-3 2,1 6)", "MULTILINESTRING ((5 -1,5 0),(0 2,-3 2,0 5))"},
      // go along left edge
      {"LINESTRING (0 3,0 5,0 7)", "GEOMETRYCOLLECTION EMPTY"},
      // go out from left edge
      {"LINESTRING (0 3,0 5,-1 7)", "LINESTRING (0 5,-1 7)"},
      // go in from left edge
      {"LINESTRING (0 3,0 5,2 7)", "GEOMETRYCOLLECTION EMPTY"},
      // triangle corner at bottom left corner
      {"LINESTRING (2 1,0 0,1 2)", "GEOMETRYCOLLECTION EMPTY"},
      // go from in to edge and back in
      {"LINESTRING (3 3,0 3,0 5,2 7)", "GEOMETRYCOLLECTION EMPTY"},
      // go from in to edge and then straight out
      {"LINESTRING (5 5,10 5,20 5)", "LINESTRING (10 5,20 5)"},
      // triangle corner at left edge
      {"LINESTRING (3 3,0 6,3 9)", "GEOMETRYCOLLECTION EMPTY"},

      // polygon completely inside
      {"POLYGON ((5 5,5 6,6 6,6 5,5 5))", "GEOMETRYCOLLECTION EMPTY"},
      // polygon completely outside
      {"POLYGON ((15 15,15 16,16 16,16 15,15 15))", "POLYGON ((15 15,16 15,16 16,15 16,15 15))"},
      // polygon surrounds the rectangle
      {"POLYGON ((-1 -1,-1 11,11 11,11 -1,-1 -1))",
       "POLYGON ((-1 -1,11 -1,11 11,-1 11,-1 -1),(0 0,0 10,10 10,10 0,0 0))"},
      // polygon cuts the rectangle
      {"POLYGON ((-1 -1,-1 5,5 5,5 -1,-1 -1))", "POLYGON ((-1 -1,5 -1,5 0,0 0,0 5,-1 5,-1 -1))"},
      // polygon with hole cuts the rectangle
      {"POLYGON ((-2 -2,-2 5,5 5,5 -2,-2 -2), (3 3,4 4,4 2,3 3))",
       "POLYGON ((-2 -2,5 -2,5 0,0 0,0 5,-2 5,-2 -2))"},
      // rectangle cuts both the polygon and the hole
      {"POLYGON ((-2 -2,-2 5,5 5,5 -2,-2 -2), (-1 -1,3 1,3 3,-1 -1))",
       "POLYGON ((-2 -2,5 -2,5 0,1 0,-1 -1,0 0,0 5,-2 5,-2 -2))"},
      // Triangle at two corners and one edge
      {
          "POLYGON ((0 0,5 10,10 0,0 0))",
          "GEOMETRYCOLLECTION EMPTY",
      },
      // Same triangle with another starting point
      {
          "POLYGON ((5 10,10 0,0 0,5 10))",
          "GEOMETRYCOLLECTION EMPTY",
      },
      // Triangle intersection at corner and edge
      {"POLYGON ((-5 -5,5 5,5 -5,-5 -5))", "POLYGON ((-5 -5,5 -5,5 0,0 0,-5 -5))"},
      // All triangles fully inside
      {"POLYGON ((0 0,0 10,10 10,0 0))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 5,0 10,10 10,0 5))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 10,10 10,5 0,0 10))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 10,10 10,5 5,0 10))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 10,5 10,0 5,0 10))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 10,10 5,0 5,0 10))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 10,10 0,0 5,0 10))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 10,5 0,0 5,0 10))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 10,5 5,0 5,0 10))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 10,7 7,3 3,0 10))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 10,5 5,5 0,0 10))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 10,10 5,5 0,0 10))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((2 5,5 7,7 5,2 5))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((2 5,5 10,7 5,2 5))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 5,5 10,5 5,0 5))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 5,5 10,10 5,0 5))", "GEOMETRYCOLLECTION EMPTY"},
      {"POLYGON ((0 5,5 7,10 5,0 5))", "GEOMETRYCOLLECTION EMPTY"},

      // No points inside, one intersection
      {"POLYGON ((-5 10,0 10,0 15,-5 10))", "POLYGON ((-5 10,0 10,0 15,-5 10))"},
      {"POLYGON ((-5 10,0 5,-5 0,-5 10))", "POLYGON ((-5 0,0 5,-5 10,-5 0))"},
      // No points inside, two intersections
      {"POLYGON ((-5 5,0 10,0 0,-5 5))", "POLYGON ((-5 5,0 0,0 10,-5 5))"},
      {"POLYGON ((-5 5,0 10,0 5,-5 5))", "POLYGON ((-5 5,0 5,0 10,-5 5))"},
      {"POLYGON ((-5 5,0 7,0 3,-5 5))", "POLYGON ((-5 5,0 3,0 7,-5 5))"},
      // One point inside
      {"POLYGON ((5 5,-5 0,-5 10,5 5))", "POLYGON ((-5 0,0.0 2.5,0.0 7.5,-5 10,-5 0))"},
      {"POLYGON ((5 0,-5 0,-5 10,5 0))", "POLYGON ((-5 0,0 0,0 5,-5 10,-5 0))"},
      {"POLYGON ((10 0,-10 0,-10 10,10 0))", "POLYGON ((-10 0,0 0,0 5,-10 10,-10 0))"},
      {"POLYGON ((5 0,-5 5,-5 10,5 0))", "POLYGON ((-5 5,0.0 2.5,0 5,-5 10,-5 5))"},
      {"POLYGON ((10 5,-10 0,-10 10,10 5))", "POLYGON ((-10 0,0.0 2.5,0.0 7.5,-10 10,-10 0))"},
      {"POLYGON ((10 10,-10 0,-10 5,10 10))", "POLYGON ((-10 0,0 5,0.0 7.5,-10 5,-10 0))"},
      {"POLYGON ((5 5,-5 -5,-5 15,5 5))", "POLYGON ((-5 -5,0 0,0 10,-5 15,-5 -5))"},
      {"POLYGON ((10 5,-10 -5,-10 15,10 5))", "POLYGON ((-10 -5,0 0,0 10,-10 15,-10 -5))"},
      {"POLYGON ((5 0,-5 0,-5 20,5 0))", "POLYGON ((-5 0,0 0,0 10,-5 20,-5 0))"},
      {"POLYGON ((10 0,-10 0,-10 20,10 0))", "POLYGON ((-10 0,0 0,0 10,-10 20,-10 0))"},
      {"POLYGON ((5 5,-10 5,0 15,5 5))", "POLYGON ((-10 5,0 5,0 10,2.5 10.0,0 15,-10 5))"},
      {"POLYGON ((5 5,-5 -5,0 15,5 5))", "POLYGON ((-5 -5,0 0,0 10,2.5 10.0,0 15,-5 -5))"},
      {"POLYGON ((5 5,-15 -20,-15 30,5 5))",
       "POLYGON ((-15 -20,1 0,0 0,0 10,1 10,-15 30,-15 -20))"},  //
      // Two points inside
      {"POLYGON ((5 7,5 3,-5 5,5 7))", "POLYGON ((-5 5,0 4,0 6,-5 5))"},
      {"POLYGON ((5 7,5 3,-5 13,5 7))", "POLYGON ((-5 13,0 8,0 10,-5 13))"},
      {"POLYGON ((6 6,4 4,-4 14,6 6))", "POLYGON ((-4 14,0 9,0 10,1 10,-4 14))"},

      // Polygon with hole which surrounds the rectangle
      {"POLYGON ((-2 -2,-2 12,12 12,12 -2,-2 -2),(-1 -1,11 -1,11 11,-1 11,-1 -1))",
       "POLYGON ((-2 -2,12 -2,12 12,-2 12,-2 -2),(-1 -1,-1 11,11 11,11 -1,-1 -1))"},
      // Polygon surrounding the rect, but with a hole inside the rect
      {"POLYGON ((-2 -2,-2 12,12 12,12 -2,-2 -2),(1 1,9 1,9 9,1 9,1 1))",
       "POLYGON ((-2 -2,12 -2,12 12,-2 12,-2 -2),(0 0,0 10,10 10,10 0,0 0))"},
      // Polygon with hole cut at the right corner
      {"POLYGON ((5 5,15 5,15 -5,5 -5,5 5),(8 1,8 -1,9 -1,9 1,8 1))",
       "POLYGON ((5 -5,15 -5,15 5,10 5,10 0,9 0,9 -1,8 -1,8 0,5 0,5 -5))"},
      // Polygon going around a corner
      {"POLYGON ((-6 5,5 5,5 -6,-6 5))", "POLYGON ((-6 5,5 -6,5 0,0 0,0 5,-6 5))"},
      // Hole in a corner
      {"POLYGON ((-15 -15,-15 15,15 15,15 -15,-15 -15),(-5 5,-5 -5,5 -5,5 5,-5 5))",
       "POLYGON ((-15 -15,15 -15,15 15,-15 15,-15 -15),(-5 -5,-5 5,0 5,0 10,10 10,10 0,5 0,5 "
       "-5,-5 -5))"},
      // Hole going around a corner
      {"POLYGON ((-15 -15,-15 15,15 15,15 -15,-15 -15),(-6 5,5 -6,5 5,-6 5))",
       "POLYGON ((-15 -15,15 -15,15 15,-15 15,-15 -15),(-6 5,0 5,0 10,10 10,10 0,5 0,5 -6,-6 5))"},
      // Surround the rectangle, hole outside rectangle
      {"POLYGON ((-15 -15,-15 15,15 15,15 -15,-15 -15),(-5 5,-6 5,-6 6,-5 6,-5 5))",
       "POLYGON ((-15 -15,15 -15,15 15,-15 15,-15 -15),(-6 5,-6 6,-5 6,-5 5,-6 5),(0 0,0 10,10 "
       "10,10 0,0 0))"},
      // Surround the rectangle, hole outside rectangle but shares edge
      {"POLYGON ((-15 -15,-15 15,15 15,15 -15,-15 -15),(-1 5,0 5,0 6,-1 6,-1 5))",
       "POLYGON ((-15 -15,15 -15,15 15,-15 15,-15 -15),(-1 5,-1 6,0 6,0 10,10 10,10 0,0 0,0 5,-1 "
       "5))"},
      // Polygon with hole, box intersects both
      {"POLYGON ((-5 1,-5 9,5 9,5 1,-5 1),(-4 8,-4 2,4 2,4 8,-4 8)))",
       "POLYGON ((-5 1,0 1,0 2,-4 2,-4 8,0 8,0 9,-5 9,-5 1))"},
      // Polygon with hole, box intersects both - variant 2
      {"POLYGON ((-15 1,-15 15,15 15,15 1,-15 1),(-1 3,-1 2,1 2,1 3,-1 3))",
       "POLYGON ((-15 1,0 1,0 2,-1 2,-1 3,0 3,0 10,10 10,10 1,15 1,15 15,-15 15,-15 1))"}};

  int errors = 0;
  for (int test = 0; test < ntests; ++test)
  {
    OGRGeometry* input;
    OGRGeometry* output;

    const char* wkt = mytests[test][0];
    string ok = mytests[test][1];

    try
    {
      auto err = OGRGeometryFactory::createFromWkt(wkt, NULL, &input);
      if (err != OGRERR_NONE)
        TEST_FAILED("Failed to parse input " + std::string(wkt));
      Fmi::OGR::normalizeWindingOrder(input);
    }
    catch (...)
    {
      TEST_FAILED("Failed to parse WKT for testing: " + std::string(mytests[test][0]));
    }
    output = OGR::polycut(*input, shape);
    string ret = exportToWkt(*output);
    OGRGeometryFactory::destroyGeometry(input);

    if (!output->IsValid())
    {
      OGRGeometry* valid = output->MakeValid();
      std::string validstr;
      if (valid != nullptr)
        validstr = OGR::exportToWkt(*valid);
      OGRGeometryFactory::destroyGeometry(output);
      OGRGeometryFactory::destroyGeometry(valid);

      ++errors;
      cerr << "Test " << test;
      cerr << "\n\tinput   :\t" << mytests[test][0] << "\n\texpected:\t" << ok << "\n\tresult  :\t"
           << ret << "\n\tvalid   :\t" << validstr << "\n";
    }
    else
    {
      OGRGeometryFactory::destroyGeometry(output);
      if (ret != ok)
      {
        ++errors;
        cerr << "Test " << test;
        cerr << "\n\tinput   :\t" << mytests[test][0] << "\n\texpected:\t" << ok
             << "\n\tresult  :\t" << ret << "\n";
      }
    }
  }

  if (errors > 0)
  {
    TEST_FAILED("Test failed with " + std::to_string(errors) + " errors");
  }

  TEST_PASSED();
}

// ----------------------------------------------------------------------

void polyclip_segmentation()
{
  using namespace Fmi;
  using Fmi::Box;
  using OGR::exportToWkt;

  Box box(0, 0, 10, 10, 10, 10);  // 0,0-->10,10 with irrelevant transformation sizes

  const double max_segment_length = 2.5;

  int ntests = 7;
  char* mytests[7][2] = {
      // polygon surrounds the rectangle
      {"POLYGON ((-1 -1,-1 11,11 11,11 -1,-1 -1))",
       "POLYGON ((0 0,2.5 0.0,5 0,7.5 0.0,10 0,10.0 2.5,10 5,10.0 7.5,10 10,7.5 10.0,5 10,2.5 "
       "10.0,0 10,0.0 7.5,0 5,0.0 2.5,0 0))"},
      // polygon covers one corner of the rectangle: the new edges along the box are split too
      {"POLYGON ((-1 -1,-1 5,5 5,5 -1,-1 -1))", "POLYGON ((0 0,2.5 0.0,5 0,5 5,0 5,0.0 2.5,0 0))"},
      // Polygon with hole which surrounds the rectangle
      {"POLYGON ((-2 -2,-2 12,12 12,12 -2,-2 -2),(-1 -1,11 -1,11 11,-1 11,-1 -1))",
       "GEOMETRYCOLLECTION EMPTY"},
      // Polygon surrounding the rect, but with a hole inside the rect
      {"POLYGON ((-2 -2,-2 12,12 12,12 -2,-2 -2),(1 1,9 1,9 9,1 9,1 1))",
       "POLYGON ((0 0,2.5 0.0,5 0,7.5 0.0,10 0,10.0 2.5,10 5,10.0 7.5,10 10,7.5 10.0,5 10,2.5 "
       "10.0,0 10,0.0 7.5,0 5,0.0 2.5,0 0),(1 1,1 9,9 9,9 1,1 1))"},
      // Surround the rectangle, hole outside rectangle
      {"POLYGON ((-15 -15,-15 15,15 15,15 -15,-15 -15),(-6 5,-5 5,-5 6,-6 6,-6 5))",
       "POLYGON ((0 0,2.5 0.0,5 0,7.5 0.0,10 0,10.0 2.5,10 5,10.0 7.5,10 10,7.5 10.0,5 10,2.5 "
       "10.0,0 10,0.0 7.5,0 5,0.0 2.5,0 0))"},
      // Surround the rectangle, hole outside rectangle but shares edge
      {"POLYGON ((-15 -15,-15 15,15 15,15 -15,-15 -15),(0 5,-1 5,-1 6,0 6,0 5))",
       "POLYGON ((0 0,2.5 0.0,5 0,7.5 0.0,10 0,10.0 2.5,10 5,10.0 7.5,10 10,7.5 10.0,5 10,2.5 "
       "10.0,0 10,0.0 7.5,0 5,0.0 2.5,0 0))"},
      // Polygon with hole, box intersects both
      {"POLYGON ((-5 1,-5 9,5 9,5 1,-5 1),(-4 8,-4 2,4 2,4 8,-4 8)))",
       "POLYGON ((0 1,5 1,5 9,0 9,0 8,4 8,4 2,0 2,0 1))"}};

  for (int test = 0; test < ntests; ++test)
  {
    OGRGeometry* input;
    OGRGeometry* output;

    const char* wkt = mytests[test][0];
    string ok = mytests[test][1];

    try
    {
      auto err = OGRGeometryFactory::createFromWkt(wkt, NULL, &input);
      if (err != OGRERR_NONE)
        TEST_FAILED("Failed to parse input " + std::string(wkt));
      Fmi::OGR::normalizeWindingOrder(input);
    }
    catch (...)
    {
      TEST_FAILED("Failed to parse WKT for testing: " + std::string(mytests[test][0]));
    }
    output = OGR::polyclip(*input, box, max_segment_length);
    string ret = exportToWkt(*output);
    OGRGeometryFactory::destroyGeometry(input);

    if (!output->IsValid())
    {
      OGRGeometry* valid = output->MakeValid();
      std::string validstr;
      if (valid != nullptr)
        validstr = OGR::exportToWkt(*valid);
      OGRGeometryFactory::destroyGeometry(output);
      OGRGeometryFactory::destroyGeometry(valid);
      TEST_FAILED("Test " + std::to_string(test) +
                  "\n\tInput   : " + std::string(mytests[test][0]) + "\n\tExpected: " + ok +
                  "\n\tGot    : " + ret + "\n\tValid   : " + validstr);
    }

    OGRGeometryFactory::destroyGeometry(output);
    if (ret != ok)
      TEST_FAILED("Input   : " + std::string(mytests[test][0]) + "\n\tExpected: " + ok +
                  "\n\tGot     : " + ret);
  }

  TEST_PASSED();
}  // namespace Tests

// ----------------------------------------------------------------------

void despeckle()
{
  using namespace Fmi;
  using Fmi::Box;
  using OGR::despeckle;
  using OGR::exportToWkt;

  Box box(0, 0, 10, 10, 10, 10);  // 0,0-->10,10 with irrelevant transformation sizes

  int ntests = 3;

  char* mytests[3][2] = {{"POLYGON ((1 1,1 5,5 5,5 1,1 1))", "POLYGON ((1 1,5 1,5 5,1 5,1 1))"},
                         {"POLYGON ((2 2,2 3,3 3,3 2,2 2))", ""},
                         {"POLYGON ((1 1,1 5,5 5,5 1,1 1), (2 2,2 3,3 3,3 2,2 2))",
                          "POLYGON ((1 1,5 1,5 5,1 5,1 1))"}};

  for (int test = 0; test < ntests; ++test)
  {
    OGRGeometry* input;
    OGRGeometry* output;

    const char* wkt = mytests[test][0];
    string ok = mytests[test][1];

    // std::cerr << "\nTEST: " << std::string(wkt) << std::endl;
    try
    {
      auto err = OGRGeometryFactory::createFromWkt(wkt, NULL, &input);
      if (err != OGRERR_NONE)
        TEST_FAILED("Failed to parse input " + std::string(wkt));
      Fmi::OGR::normalizeWindingOrder(input);
    }
    catch (...)
    {
      TEST_FAILED("Failed to parse WKT for testing: " + std::string(mytests[test][0]));
    }
    output = OGR::despeckle(*input, 2e-6);  // Note: The API multiplies by 1e6
    string ret = (output ? exportToWkt(*output) : "");
    OGRGeometryFactory::destroyGeometry(input);
    OGRGeometryFactory::destroyGeometry(output);
    if (ret != ok)
      TEST_FAILED("Input   : " + std::string(mytests[test][0]) + "\n\tExpected: " + ok +
                  "\n\tGot     : " + ret);
  }

  TEST_PASSED();
}

// ----------------------------------------------------------------------

void despeckle_geography()
{
  using namespace Fmi;
  using Fmi::Box;
  using OGR::despeckle;
  using OGR::exportToWkt;

  Box box(0, 0, 10, 10, 10, 10);  // 0,0-->10,10 with irrelevant transformation sizes

  int ntests = 3;

  char* mytests[3][2] = {{"POLYGON ((1 1,1 5,5 5,5 1,1 1))", "POLYGON ((1 1,5 1,5 5,1 5,1 1))"},
                         {"POLYGON ((2 2,2 3,3 3,3 2,2 2))", ""},
                         {"POLYGON ((1 1,1 5,5 5,5 1,1 1), (2 2,2 3,3 3,3 2,2 2))",
                          "POLYGON ((1 1,5 1,5 5,1 5,1 1))"}};

  OGRSpatialReference wgs84;
  wgs84.SetFromUserInput("WGS84");

  for (int test = 0; test < ntests; ++test)
  {
    OGRGeometry* input;
    OGRGeometry* output;

    const char* wkt = mytests[test][0];
    string ok = mytests[test][1];

    // std::cerr << "\nTEST: " << std::string(wkt) << std::endl;
    try
    {
      auto err = OGRGeometryFactory::createFromWkt(wkt, &wgs84, &input);
      if (err != OGRERR_NONE)
        TEST_FAILED("Failed to parse input " + std::string(wkt));
      Fmi::OGR::normalizeWindingOrder(input);
    }
    catch (...)
    {
      TEST_FAILED("Failed to parse WKT for testing: " + std::string(mytests[test][0]));
    }
    output = OGR::despeckle(*input, 100000);  // Note: The API multiplies by 1e6 to get m^2
    string ret = (output ? exportToWkt(*output) : "");
    OGRGeometryFactory::destroyGeometry(input);
    OGRGeometryFactory::destroyGeometry(output);
    if (ret != ok)
      TEST_FAILED("Input   : " + std::string(mytests[test][0]) + "\n\tExpected: " + ok +
                  "\n\tGot     : " + ret);
  }

  TEST_PASSED();
}

// ----------------------------------------------------------------------

void grid_north_wgs84()
{
  // For latlon itself north is always at 0
  Fmi::CoordinateTransformation trans("WGS84", "WGS84");

  auto result = Fmi::OGR::gridNorth(trans, 25, 60);
  if (!result)
    TEST_FAILED("Failed to establish WGS84 north at 25,60");
  if (*result != 0)
    TEST_FAILED("Expecting WGS84 north 0 at 25,60 but got " + std::to_string(*result));
  TEST_PASSED();
}

// ----------------------------------------------------------------------

void grid_north_epsg_4326()
{
  Fmi::CoordinateTransformation trans("WGS84", "EPSG:4326");

  auto result = Fmi::OGR::gridNorth(trans, 25, 60);
  if (!result)
    TEST_FAILED("Failed to establish EPSG:4326 north at 25,60");
  if (*result != 0)
    TEST_FAILED("Expecting WGS84 north 0 at 25,60 but got " + std::to_string(*result));
  TEST_PASSED();
}
// ----------------------------------------------------------------------

void grid_north_epsga_4326()
{
  Fmi::CoordinateTransformation trans("WGS84", "EPSGA:4326");

  auto result = Fmi::OGR::gridNorth(trans, 25, 60);
  if (!result)
    TEST_FAILED("Failed to establish EPSGA:4326 north at 25,60");
  if (*result != 0)
    TEST_FAILED("Expecting WGS84 north 0 at 25,60 but got " + std::to_string(*result));
  TEST_PASSED();
}

// ----------------------------------------------------------------------

void grid_north_epsg_3035()
{
  Fmi::CoordinateTransformation trans("WGS84", "EPSG:3035");

  // Helsinki
  auto result = Fmi::OGR::gridNorth(trans, 25, 60);
  auto expected = -12.762637;
  if (!result)
    TEST_FAILED("Failed to establish EPSG:3035 north at 25,60");
  if (std::abs(*result - expected) > 0.0001)
    TEST_FAILED("Expecting EPSG:3035 north " + std::to_string(expected) + " at 25,60 but got " +
                std::to_string(*result));

  // Stockholm
  result = Fmi::OGR::gridNorth(trans, 18, 60);
  expected = -6.815401;
  if (!result)
    TEST_FAILED("Failed to establish EPSG:3035 north at 18,60");
  if (std::abs(*result - expected) > 0.0001)
    TEST_FAILED("Expecting EPSG:3035 north " + std::to_string(expected) + " at 18,60 but got " +
                std::to_string(*result));

  TEST_PASSED();
}

// ----------------------------------------------------------------------

void grid_north_epsg_3034()
{
  Fmi::CoordinateTransformation trans("WGS84", "EPSG:3034");

  // Helsinki
  auto result = Fmi::OGR::gridNorth(trans, 25, 60);
  auto expected = -11.630724;
  if (!result)
    TEST_FAILED("Failed to establish EPSG:3034 north at 25,60");
  if (std::abs(*result - expected) > 0.0001)
    TEST_FAILED("Expecting EPSG:3034 north " + std::to_string(expected) + " at 25,60 but got " +
                std::to_string(*result));

  // Stockholm
  result = Fmi::OGR::gridNorth(trans, 18, 60);
  expected = -6.203053;
  if (!result)
    TEST_FAILED("Failed to establish EPSG:3034 north at 18,60");
  if (std::abs(*result - expected) > 0.0001)
    TEST_FAILED("Expecting EPSG:3034 north " + std::to_string(expected) + " at 18,60 but got " +
                std::to_string(*result));

  TEST_PASSED();
}

// ----------------------------------------------------------------------

void grid_north_smartmet_editor()
{
  Fmi::CoordinateTransformation trans("WGS84",
                                      "+proj=stere +lat_0=90 +lat_ts=60 +lon_0=20 +k=1 +x_0=0 "
                                      "+y_0=0 +a=6371220 +b=6371220 +units=m +no_defs");

  // Helsinki
  auto result = Fmi::OGR::gridNorth(trans, 25, 60);
  auto expected = -5;
  if (!result)
    TEST_FAILED("Failed to establish polster north at 25,60");
  if (std::abs(*result - expected) > 0.0001)
    TEST_FAILED("Expecting polster north " + std::to_string(expected) + " at 25,60 but got " +
                std::to_string(*result));

  // Stockholm
  result = Fmi::OGR::gridNorth(trans, 18, 60);
  expected = 2;
  if (!result)
    TEST_FAILED("Failed to establish polster north at 18,60");
  if (std::abs(*result - expected) > 0.0001)
    TEST_FAILED("Expecting polster north " + std::to_string(expected) + " at 18,60 but got " +
                std::to_string(*result));

  TEST_PASSED();
}

// ----------------------------------------------------------------------

void grid_north_rotlatlon_proj()
{
  Fmi::CoordinateTransformation trans(
      "WGS84",
      "+proj=ob_tran +o_proj=eqc +o_lon_p=0 +o_lat_p=30 +lon_0=0 +R=6371220 +wktext +over "
      "+towgs84=0,0,0 +no_defs");

  // Helsinki
  auto result = Fmi::OGR::gridNorth(trans, 25, 60);
  auto expected = -21.499203;
  if (!result)
    TEST_FAILED("Failed to establish rotlatlon north at 25,60");
  if (std::abs(*result - expected) > 0.0001)
    TEST_FAILED("Expecting rotlatlon north " + std::to_string(expected) + " at 25,60 but got " +
                std::to_string(*result));

  // Stockholm
  result = Fmi::OGR::gridNorth(trans, 18, 60);
  expected = -15.527667;
  if (!result)
    TEST_FAILED("Failed to establish rotlatlon north at 18,60");
  if (std::abs(*result - expected) > 0.0001)
    TEST_FAILED("Expecting rotlatlon north " + std::to_string(expected) + " at 18,60 but got " +
                std::to_string(*result));

  TEST_PASSED();
}

// ----------------------------------------------------------------------

void grid_north_rotlatlon_wkt()
{
  Fmi::CoordinateTransformation trans(
      "WGS84",
      R"(PROJCS["Plate_Carree",GEOGCS["FMI_Sphere",DATUM["FMI_2007",SPHEROID["FMI_Sphere",6371220,0]],PRIMEM["Greenwich",0],UNIT["Degree",0.017453292519943295]],PROJECTION["Plate_Carree"],EXTENSION["PROJ4","+proj=ob_tran +o_proj=longlat +o_lon_p=-180 +o_lat_p=30 +a=6371220 +k=1 +wktext"],UNIT["Meter",1]])");

  // This test is known to fail in GDAL 3.0, but may start working again in GDAL 3.1

  // Helsinki
  auto result = Fmi::OGR::gridNorth(trans, 25, 60);
  auto expected = -21.503683;
  if (!result)
    TEST_FAILED("Failed to establish rotlatlon north at 25,60");
  if (std::abs(*result - expected) > 0.0001)
    TEST_FAILED("Expecting rotlatlon north " + std::to_string(expected) + " at 25,60 but got " +
                std::to_string(*result));

  // Stockholm
  result = Fmi::OGR::gridNorth(trans, 18, 60);
  expected = -15.529383;
  if (!result)
    TEST_FAILED("Failed to establish rotlatlon north at 18,60");
  if (std::abs(*result - expected) > 0.0001)
    TEST_FAILED("Expecting rotlatlon north " + std::to_string(expected) + " at 18,60 but got " +
                std::to_string(*result));

  TEST_PASSED();
}  // namespace Tests

// ----------------------------------------------------------------------

void construct_geometry()
{
  using namespace Fmi;

  OGR::CoordinatePoints points{{24, 60}, {25, 60}, {25, 61}, {24, 60}};

  {
    std::unique_ptr<OGRGeometry> geom(OGR::constructGeometry(points, wkbPolygon, 4326));
    const string ok = "POLYGON ((24 60,25 60,25 61,24 60))";
    const string ret = OGR::exportToWkt(*geom, 1);
    if (ret != ok)
      TEST_FAILED("Expected " + ok + ", got " + ret);
  }
  {
    std::unique_ptr<OGRGeometry> geom(OGR::constructGeometry(points, wkbLineString, 4326));
    const string ok = "LINESTRING (24 60,25 60,25 61,24 60)";
    const string ret = OGR::exportToWkt(*geom, 1);
    if (ret != ok)
      TEST_FAILED("Expected " + ok + ", got " + ret);
  }
  {
    OGR::CoordinatePoints point{{24.5, 60.25}};
    std::unique_ptr<OGRGeometry> geom(OGR::constructGeometry(point, wkbPoint, 4326));
    const string ok = "POINT (24.5 60.25)";
    const string ret = OGR::exportToWkt(*geom);
    if (ret != ok)
      TEST_FAILED("Expected " + ok + ", got " + ret);
  }

  TEST_PASSED();
}

// ----------------------------------------------------------------------

void despeckle_empty()
{
  using namespace Fmi;

  const char* inputs[] = {"POLYGON EMPTY", "MULTIPOLYGON (EMPTY,((0 0,0 10,10 10,10 0,0 0)))"};
  const char* expected[] = {"", "MULTIPOLYGON (((0 0,0 10,10 10,10 0,0 0)))"};

  for (int i = 0; i < 2; i++)
  {
    OGRGeometry* input = nullptr;
    if (OGRGeometryFactory::createFromWkt(inputs[i], nullptr, &input) != OGRERR_NONE)
      TEST_FAILED(std::string("Failed to parse ") + inputs[i]);
    std::unique_ptr<OGRGeometry> in(input);
    // The limit is in square kilometers, and the test polygon is tiny
    std::unique_ptr<OGRGeometry> out(OGR::despeckle(*in, 1e-9));
    const string ret = (out ? OGR::exportToWkt(*out) : "");
    if (ret != expected[i])
      TEST_FAILED(std::string("Input ") + inputs[i] + ": expected '" + expected[i] + "', got '" +
                  ret + "'");
  }
  TEST_PASSED();
}

// ----------------------------------------------------------------------

void polyclip_box_boundary()
{
  using namespace Fmi;
  using Fmi::Box;

  Box box(0, 0, 10, 10, 10, 10);

  // Polygons which cover the box and run along its top or right edge or through a corner
  const char* inputs[] = {"POLYGON ((-10 -5,10 -5,10 15,-10 15,-10 -5))",
                          "POLYGON ((-10 -5,15 -5,15 10,-10 10,-10 -5))",
                          "POLYGON ((-5 -5,10 0,15 15,-5 15,-5 -5))",
                          "POLYGON ((0 -5,15 -5,15 15,0 15,0 -5))",
                          "POLYGON ((-5 0,15 0,15 15,-5 15,-5 0))"};

  const string ok = "POLYGON ((0 0,10 0,10 10,0 10,0 0))";

  for (const auto* wkt : inputs)
  {
    OGRGeometry* input = nullptr;
    if (OGRGeometryFactory::createFromWkt(wkt, nullptr, &input) != OGRERR_NONE)
      TEST_FAILED(std::string("Failed to parse ") + wkt);
    std::unique_ptr<OGRGeometry> in(input);
    OGR::normalizeWindingOrder(in.get());
    std::unique_ptr<OGRGeometry> out(OGR::polyclip(*in, box));
    const string ret = OGR::exportToWkt(*out);
    if (ret != ok)
      TEST_FAILED(std::string("Input ") + wkt + ": expected " + ok + ", got " + ret);
  }
  TEST_PASSED();
}

// An edge from the outside of the box through its corner to the inside. With coordinates
// which are not integers the calculated intersections with both box edges at the corner may
// fall just outside the box, and the part of the polygon in the box was then lost.
void polyclip_edge_through_corner_scaled()
{
  using namespace Fmi;
  using Fmi::Box;

  // Diamonds whose edge passes through a corner of the box 0,0...10,10
  const double diamonds[4][4][2] = {{{4, 4}, {-1, 8}, {-4, 4}, {-1, -1}},
                                    {{6, 4}, {11, -1}, {14, 4}, {11, 8}},
                                    {{6, 6}, {11, 2}, {14, 6}, {11, 11}},
                                    {{4, 6}, {-1, 11}, {-4, 6}, {-1, 2}}};
  const double expected = 14.4;

  // Metres per degree in different projections and other factors
  const double scales[] = {
      1, 111319.49079327357, 111194.92664455873, 110574.38855779878, 0.1, 1.0 / 3, M_PI};

  for (const double scale : scales)
  {
    Box box(0, 0, 10 * scale, 10 * scale, 10, 10);
    for (const auto& diamond : diamonds)
    {
      auto* ring = new OGRLinearRing;
      for (const auto& p : diamond)
        ring->addPoint(p[0] * scale, p[1] * scale);
      ring->closeRings();
      OGRPolygon poly;
      poly.addRingDirectly(ring);
      OGR::normalizeWindingOrder(&poly);

      std::unique_ptr<OGRGeometry> out(OGR::polyclip(poly, box));
      const double area = RandomSlivers::area(*out) / (scale * scale);
      if (std::abs(area - expected) > 1e-9)
        TEST_FAILED("Input " + OGR::exportToWkt(poly) + ": expected area " +
                    std::to_string(expected) + ", got " + std::to_string(area));
    }
  }
  TEST_PASSED();
}

// A hole crossing the box edge exactly at its vertices, the exterior surrounds the box
void polyclip_hole_through_edge_at_vertices()
{
  using namespace Fmi;
  using Fmi::Box;

  Box box(0, 0, 10, 10, 10, 10);

  struct Case
  {
    const char* wkt;
    const char* ok;
  };

  const Case cases[] = {
      // the hole starts inside the box
      {"POLYGON ((-15 -15,15 -15,15 15,-15 15,-15 -15),(5 5,0 3,-3 5,0 7,5 5))",
       "POLYGON ((0 0,10 0,10 10,0 10,0 7,5 5,0 3,0 0))"},
      // the hole starts outside the box
      {"POLYGON ((-15 -15,15 -15,15 15,-15 15,-15 -15),(-3 5,0 7,5 5,0 3,-3 5))",
       "POLYGON ((0 0,10 0,10 10,0 10,0 7,5 5,0 3,0 0))"},
      // a hole touching the edge at one vertex only remains a hole
      {"POLYGON ((-15 -15,15 -15,15 15,-15 15,-15 -15),(5 5,0 5,5 7,5 5))",
       "POLYGON ((0 0,10 0,10 10,0 10,0 0),(0 5,5 7,5 5,0 5))"}};

  for (const auto& test : cases)
  {
    OGRGeometry* input = nullptr;
    if (OGRGeometryFactory::createFromWkt(test.wkt, nullptr, &input) != OGRERR_NONE)
      TEST_FAILED(std::string("Failed to parse ") + test.wkt);
    std::unique_ptr<OGRGeometry> in(input);
    OGR::normalizeWindingOrder(in.get());
    std::unique_ptr<OGRGeometry> out(OGR::polyclip(*in, box));
    const string ret = OGR::exportToWkt(*out);
    if (ret != test.ok)
      TEST_FAILED(std::string("Input ") + test.wkt + ": expected " + test.ok + ", got " + ret);
  }
  TEST_PASSED();
}

// A hole outside the shape touching it at the first vertex of the hole
void polycut_shape_rect_touching_hole()
{
  using namespace Fmi;

  Fmi::Shape_sptr shape = std::make_shared<Shape_rect>(0, 0, 10, 10);

  // The same hole starting from each of its vertices: the rectangle must be cut out every time
  const char* inputs[] = {
      "POLYGON ((-20 -20,20 -20,20 20,-20 20,-20 -20),(10 5,13 7,13 3,10 5))",
      "POLYGON ((-20 -20,20 -20,20 20,-20 20,-20 -20),(13 7,13 3,10 5,13 7))",
      "POLYGON ((-20 -20,20 -20,20 20,-20 20,-20 -20),(13 3,10 5,13 7,13 3))"};

  for (const auto* wkt : inputs)
  {
    OGRGeometry* input = nullptr;
    if (OGRGeometryFactory::createFromWkt(wkt, nullptr, &input) != OGRERR_NONE)
      TEST_FAILED(std::string("Failed to parse ") + wkt);
    std::unique_ptr<OGRGeometry> in(input);
    OGR::normalizeWindingOrder(in.get());
    std::unique_ptr<OGRGeometry> out(OGR::polycut(*in, shape));
    auto* poly = dynamic_cast<OGRPolygon*>(out.get());
    if (poly == nullptr)
      TEST_FAILED(std::string("Input ") + wkt + ": expected a polygon, got " +
                  OGR::exportToWkt(*out));
    const double area = poly->get_Area();
    if (std::abs(area - 1494) > 1e-6)
      TEST_FAILED(std::string("Input ") + wkt + ": expected area 1494, got " +
                  std::to_string(area) + " for " + OGR::exportToWkt(*out));
  }
  TEST_PASSED();
}

// A polygon passing through a corner of the rectangle, and a hole surrounding the rectangle and
// running along its top edge. Neither goes through the inside of the rectangle.
void polycut_shape_rect_touching_corner_and_edge()
{
  using namespace Fmi;

  Fmi::Shape_sptr shape = std::make_shared<Shape_rect>(0, 0, 10, 10);

  // The areas are those of the GEOS difference
  const std::pair<const char*, double> tests[] = {
      // The rectangle is inside the polygon and is cut out of it
      {"POLYGON ((-5 -5,15 -5,15 5,10 10,5 15,-5 15,-5 -5))", 250},
      // The rectangle is inside the hole, there is nothing to cut
      {"POLYGON ((-20 -20,20 -20,20 20,-20 20,-20 -20),(-1 0,5 -1,11 0,11 10,-1 10,-1 0))",
       1474}};

  for (const auto& test : tests)
  {
    const auto* wkt = test.first;
    OGRGeometry* input = nullptr;
    if (OGRGeometryFactory::createFromWkt(wkt, nullptr, &input) != OGRERR_NONE)
      TEST_FAILED(std::string("Failed to parse ") + wkt);
    std::unique_ptr<OGRGeometry> in(input);
    OGR::normalizeWindingOrder(in.get());
    std::unique_ptr<OGRGeometry> out(OGR::polycut(*in, shape));
    auto* poly = dynamic_cast<OGRPolygon*>(out.get());
    if (poly == nullptr)
      TEST_FAILED(std::string("Input ") + wkt + ": expected a polygon, got " +
                  OGR::exportToWkt(*out));
    const double area = poly->get_Area();
    if (std::abs(area - test.second) > 1e-6)
      TEST_FAILED(std::string("Input ") + wkt + ": expected area " + std::to_string(test.second) +
                  ", got " + std::to_string(area) + " for " + OGR::exportToWkt(*out));
    if (!poly->IsValid())
      TEST_FAILED(std::string("Input ") + wkt + ": invalid result " + OGR::exportToWkt(*out));
  }
  TEST_PASSED();
}

// The spike of polyclip_spike clipped with a rectangle shape
void polyclip_shape_rect_spike()
{
  using namespace Fmi;

  Fmi::Shape_sptr shape = std::make_shared<Shape_rect>(0, 0, 10, 10);

  const std::string wkt = "POLYGON ((-1 5,1e-20 5,-1 0,-1 5))";
  const string ok = "GEOMETRYCOLLECTION EMPTY";

  OGRGeometry* input = nullptr;
  if (OGRGeometryFactory::createFromWkt(wkt.c_str(), nullptr, &input) != OGRERR_NONE)
    TEST_FAILED("Failed to parse " + wkt);
  std::unique_ptr<OGRGeometry> in(input);
  OGR::normalizeWindingOrder(in.get());
  std::unique_ptr<OGRGeometry> out(OGR::polyclip(*in, shape));
  const string ret = out ? OGR::exportToWkt(*out) : ok;
  if (ret != ok)
    TEST_FAILED("Input " + wkt + ": expected " + ok + ", got " + ret);
  TEST_PASSED();
}

// Clipping with circles whose intersection points are not exactly on the circle
void polyclip_shape_circle_accuracy()
{
  using namespace Fmi;

  struct Case
  {
    double radius;
    const char* wkt;
    double area;
  };

  // A large circle cut by a vertical line: the segment x < 30000.3 of the circle.
  // A quarter of a small circle whose crossing point with the y-axis is rounded to y > radius.
  const double r = 50000;
  const double d = 30000.3;
  const double segment = M_PI * r * r - (r * r * acos(d / r) - d * sqrt(r * r - d * d));

  const Case cases[] = {
      {r, "POLYGON ((-90000 -90000,30000.3 -90000,30000.3 90000,-90000 90000,-90000 -90000))",
       segment},
      {4.99999995, "POLYGON ((0 0,10 0,10 10,0 10,0 0))", M_PI * 25 / 4}};

  for (const auto& test : cases)
  {
    Fmi::Shape_sptr shape = std::make_shared<Shape_circle>(0, 0, test.radius);

    OGRGeometry* input = nullptr;
    if (OGRGeometryFactory::createFromWkt(test.wkt, nullptr, &input) != OGRERR_NONE)
      TEST_FAILED(std::string("Failed to parse ") + test.wkt);
    std::unique_ptr<OGRGeometry> in(input);
    OGR::normalizeWindingOrder(in.get());
    std::unique_ptr<OGRGeometry> out(OGR::polyclip(*in, shape));
    auto* poly = dynamic_cast<OGRPolygon*>(out.get());
    if (poly == nullptr)
      TEST_FAILED(std::string("Input ") + test.wkt + ": expected a polygon");
    // The circle is approximated with line segments
    const double area = poly->get_Area();
    if (std::abs(area - test.area) > 0.001 * test.area)
      TEST_FAILED(std::string("Input ") + test.wkt + ": expected area " +
                  std::to_string(test.area) + ", got " + std::to_string(area));
  }
  TEST_PASSED();
}

// ----------------------------------------------------------------------
// Randomized comparison of circle and sphere clipping with the general GEOS overlay.
//
// The polygons are the lattice polygons of RandomLattice around a circle of radius 5 centred at
// lattice point 5,5: twelve lattice points lie exactly on the circle and the lines x=0, x=10,
// y=0 and y=10 are tangents, so rings pass through the circle at vertices, touch it
// tangentially, cross it as holes with no vertex inside, cover most of it, in both windings.
//
// Reference: geos::operation::overlayng::OverlayNG (INTERSECTION for clipping, DIFFERENCE for
// cutting) of the polygon with the circle given as an ordinary polygon of 3600 vertices. The
// clippers approximate the arcs they add with their own step (1 degree for the circle, 0.5
// degrees for the sphere), so areas are compared with a tolerance of 1e-4 of the circle area,
// about twice the area lost by a 1 degree polygon approximation of the whole circle. Results
// must also be valid.
//
// Shape_sphere is a circle on the earth: centre in longitude/latitude, radius in metres. The
// lattice is placed in the azimuthal equidistant projection centred at the centre (OGR SetAE),
// where the sphere is a planar circle (unit 10 km, radius 50 km), and the vertices are given to
// the clipper in longitude/latitude. Input edges are straight lines in longitude/latitude, so
// the reference is calculated in longitude/latitude: the 3600 vertex circle is projected back
// vertex by vertex, and the areas and lengths of the results are measured in longitude/latitude.

namespace RandomCircle
{
using RandomLattice::make_convex;
using RandomLattice::make_star;
using RandomSlivers::area;
using RandomSlivers::Generator;
using RandomSlivers::make_geos_ring;
using RandomSlivers::make_ogr_ring;
using RandomSlivers::Points;

struct Setup
{
  Fmi::Shape_sptr shape;
  double scale = 1;  // lattice unit in the plane
  std::unique_ptr<OGRCoordinateTransformation> to_input;

  explicit Setup(bool sphere)
  {
    if (!sphere)
    {
      shape = std::make_shared<Fmi::Shape_circle>(0, 0, 5);
      return;
    }
    scale = 10000;
    shape = std::make_shared<Fmi::Shape_sphere>(25, 60, 5 * scale);
    OGRSpatialReference latlon;
    latlon.importFromEPSG(4326);
    latlon.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
    OGRSpatialReference ae;
    ae.SetAE(60, 25, 0, 0);
    ae.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
    to_input.reset(OGRCreateCoordinateTransformation(&ae, &latlon));
  }

  // Lattice to plane coordinates, the circle is centred at the origin
  Points plane(const Points& pts) const
  {
    Points ret;
    for (const auto& p : pts)
      ret.emplace_back((p.first - 5) * scale, (p.second - 5) * scale);
    return ret;
  }

  // Plane to shape coordinates
  Points input(const Points& pts) const
  {
    Points ret = pts;
    if (to_input)
      for (auto& p : ret)
        if (!to_input->Transform(1, &p.first, &p.second))
          throw std::runtime_error("projection failed");
    return ret;
  }

  std::unique_ptr<geos::geom::Polygon> circle(const geos::geom::GeometryFactory& factory) const
  {
    Points pts;
    const int n = 3600;
    // Exact coordinates at the multiples of 90 degrees where the lattice tangents touch
    auto exact = [](double v) { return std::abs(v) < 1e-9 ? 0.0 : v; };
    for (int i = 0; i < n; i++)
      pts.emplace_back(5 * scale * exact(cos(2 * M_PI * i / n)),
                       5 * scale * exact(sin(2 * M_PI * i / n)));
    pts.push_back(pts.front());
    return factory.createPolygon(make_geos_ring(factory, input(pts)));
  }
};

double length(const OGRGeometry& geom)
{
  if (const auto* line = dynamic_cast<const OGRLineString*>(&geom))
    return line->get_Length();
  double sum = 0;
  if (const auto* coll = dynamic_cast<const OGRGeometryCollection*>(&geom))
    for (int i = 0; i < coll->getNumGeometries(); i++)
      sum += length(*coll->getGeometryRef(i));
  return sum;
}

struct Counts
{
  int tested = 0;
  int wrong = 0;
  int invalid = 0;
  int exceptions = 0;
  int errors() const { return wrong + invalid + exceptions; }
  std::string str() const
  {
    return std::to_string(wrong) + " wrong, " + std::to_string(invalid) + " invalid, " +
           std::to_string(exceptions) + " exceptions of " + std::to_string(tested);
  }
};

void report(Counts& counts,
            const std::string& what,
            const OGRGeometry& input,
            double expected,
            double got,
            const std::string& result)
{
  if (counts.errors() <= 5)
    std::cerr << "\n\t" << what << "\n\tinput   :\t" << Fmi::OGR::exportToWkt(input, 17)
              << "\n\texpected:\t" << expected << "\n\tresult  :\t" << got << " " << result << "\n";
}

void run_polygons(bool keep_inside, bool sphere)
{
  using geos::operation::overlayng::OverlayNG;
  const Setup setup(sphere);
  const Points shell = setup.plane({{-20, -20}, {30, -20}, {30, 30}, {-20, 30}, {-20, -20}});

  auto factory = geos::geom::GeometryFactory::create();
  auto geoscircle = setup.circle(*factory);
  const double tolerance = 1e-4 * geoscircle->getArea();

  Generator gen;
  Counts counts;

  for (int n = 0; n < 1500; n++)
  {
    const auto ring = setup.plane(n % 2 == 0 ? make_convex(gen) : make_star(gen));
    if (ring.size() < 4)
      continue;

    for (int hole = 0; hole < 2; hole++)
    {
      std::unique_ptr<geos::geom::Polygon> geospoly;
      if (hole != 0)
      {
        std::vector<std::unique_ptr<geos::geom::LinearRing>> holes;
        holes.push_back(make_geos_ring(*factory, setup.input(ring)));
        geospoly =
            factory->createPolygon(make_geos_ring(*factory, setup.input(shell)), std::move(holes));
      }
      else
        geospoly = factory->createPolygon(make_geos_ring(*factory, setup.input(ring)));
      if (!geospoly->isValid())
        continue;

      const double expected =
          OverlayNG::overlay(geospoly.get(),
                             geoscircle.get(),
                             keep_inside ? OverlayNG::INTERSECTION : OverlayNG::DIFFERENCE)
              ->getArea();

      for (int reversed = 0; reversed < 2; reversed++)
      {
        OGRPolygon input;
        if (hole != 0)
          input.addRingDirectly(make_ogr_ring(setup.input(shell), reversed));
        input.addRingDirectly(make_ogr_ring(setup.input(ring), reversed));
        Fmi::OGR::normalizeWindingOrder(&input);
        ++counts.tested;

        try
        {
          Fmi::Shape_sptr shape = setup.shape;
          std::unique_ptr<OGRGeometry> output(keep_inside ? Fmi::OGR::polyclip(input, shape)
                                                          : Fmi::OGR::polycut(input, shape));
          if (!output)
            output = std::make_unique<OGRPolygon>();
          const std::string wkt = Fmi::OGR::exportToWkt(*output, 17);
          const bool valid = (output->IsEmpty() != 0 || output->IsValid() != 0);
          const double got = area(*output);
          if (!valid)
            ++counts.invalid;
          else if (std::abs(got - expected) > tolerance)
            ++counts.wrong;
          else
            continue;
          report(counts, valid ? "wrong area" : "invalid", input, expected, got, wkt);
        }
        catch (...)
        {
          ++counts.exceptions;
          report(counts, "exception", input, expected, 0, "");
        }
      }
    }
  }

  if (counts.tested < 3000)
    TEST_FAILED("Only " + std::to_string(counts.tested) + " valid random polygons");
  if (counts.errors() > 0)
    TEST_FAILED("Test failed: " + counts.str());
}

std::string run_lines(bool keep_inside, bool sphere)
{
  using geos::operation::overlayng::OverlayNG;
  const Setup setup(sphere);
  auto factory = geos::geom::GeometryFactory::create();
  auto geoscircle = setup.circle(*factory);
  const double r = geoscircle->getLength() / (2 * M_PI);  // in input coordinates

  Generator gen;
  Counts counts;

  for (int n = 0; n < 1500; n++)
  {
    auto pts = setup.input(setup.plane(make_star(gen)));
    if (pts.size() < 4)
      continue;
    pts.pop_back();  // an open line
    if (n % 3 == 0)
      std::reverse(pts.begin(), pts.end());

    // Segment by segment, since the overlay dissolves the parts of a line running over itself
    double expected = 0;
    for (std::size_t i = 1; i < pts.size(); i++)
    {
      auto seq = std::make_unique<geos::geom::CoordinateSequence>();
      seq->add(geos::geom::CoordinateXY(pts[i - 1].first, pts[i - 1].second));
      seq->add(geos::geom::CoordinateXY(pts[i].first, pts[i].second));
      auto geosline = factory->createLineString(std::move(seq));
      expected += OverlayNG::overlay(geosline.get(),
                                     geoscircle.get(),
                                     keep_inside ? OverlayNG::INTERSECTION : OverlayNG::DIFFERENCE)
                      ->getLength();
    }

    OGRLineString input;
    for (const auto& p : pts)
      input.addPoint(p.first, p.second);
    ++counts.tested;

    try
    {
      Fmi::Shape_sptr shape = setup.shape;
      std::unique_ptr<OGRGeometry> output(keep_inside ? Fmi::OGR::lineclip(input, shape)
                                                      : Fmi::OGR::linecut(input, shape));
      if (!output)
        output = std::make_unique<OGRLineString>();
      const std::string wkt = Fmi::OGR::exportToWkt(*output, 17);
      const double got = length(*output);
      // A tangent of the 3600 vertex polygon may differ from that of the circle by 1e-3 * r
      if (std::abs(got - expected) <= 2e-3 * r)
        continue;
      ++counts.wrong;
      report(counts, "wrong length", input, expected, got, wkt);
    }
    catch (...)
    {
      ++counts.exceptions;
      report(counts, "exception", input, expected, 0, "");
    }
  }

  if (counts.errors() > 0)
    return std::string(sphere ? "sphere " : "circle ") +
           (keep_inside ? "lineclip: " : "linecut: ") + counts.str() + "\n";
  return "";
}
}  // namespace RandomCircle

void polyclip_shape_circle_randomized()
{
  RandomCircle::run_polygons(true, false);
  TEST_PASSED();
}

void polycut_shape_circle_randomized()
{
  RandomCircle::run_polygons(false, false);
  TEST_PASSED();
}

void polyclip_shape_sphere_randomized()
{
  RandomCircle::run_polygons(true, true);
  TEST_PASSED();
}

void polycut_shape_sphere_randomized()
{
  RandomCircle::run_polygons(false, true);
  TEST_PASSED();
}

void lineclip_shape_circle_randomized()
{
  const std::string errors =
      RandomCircle::run_lines(true, false) + RandomCircle::run_lines(false, false) +
      RandomCircle::run_lines(true, true) + RandomCircle::run_lines(false, true);
  if (!errors.empty())
    TEST_FAILED(errors);
  TEST_PASSED();
}

// A sphere of radius 50 km at 20E 60.3N crossed by edges along 60N from 10E to 30E. The input
// edges are straight in longitude/latitude, so the parallel crosses the circle, while the
// straight line between the projected end points passes far south of it. Reference: OGR
// Intersection/Difference in longitude/latitude with the circle as a 3600 vertex polygon
// projected back from the azimuthal equidistant plane of the sphere.

void polyclip_shape_sphere_long_edges()
{
  const double r = 50000;
  Fmi::Shape_sptr shape = std::make_shared<Fmi::Shape_sphere>(20, 60.3, r);

  OGRSpatialReference latlon;
  latlon.importFromEPSG(4326);
  latlon.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
  OGRSpatialReference ae;
  ae.SetAE(60.3, 20, 0, 0);
  ae.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
  std::unique_ptr<OGRCoordinateTransformation> to_latlon(
      OGRCreateCoordinateTransformation(&ae, &latlon));
  std::unique_ptr<OGRCoordinateTransformation> to_ae(
      OGRCreateCoordinateTransformation(&latlon, &ae));

  auto* ring = new OGRLinearRing;
  for (int i = 0; i < 3600; i++)
  {
    double x = r * cos(2 * M_PI * i / 3600);
    double y = r * sin(2 * M_PI * i / 3600);
    to_latlon->Transform(1, &x, &y);
    ring->addPoint(x, y);
  }
  ring->closeRings();
  OGRPolygon circle;
  circle.addRingDirectly(ring);
  const double tolerance = 1e-4 * circle.get_Area();

  std::string errors;
  auto check = [&](const std::string& what, OGRGeometry* result, const OGRGeometry* expected)
  {
    std::unique_ptr<OGRGeometry> got(result);
    std::unique_ptr<const OGRGeometry> ref(expected);
    const double a = (got ? RandomSlivers::area(*got) : 0);
    const double b = RandomSlivers::area(*ref);
    if (std::abs(a - b) > tolerance)
      errors += "\n\t" + what + ": area " + std::to_string(a) + ", expected " +
                std::to_string(b);
  };

  OGRPolygon box;
  auto* shell = new OGRLinearRing;
  shell->addPoint(10, 60);
  shell->addPoint(10, 70);
  shell->addPoint(30, 70);
  shell->addPoint(30, 60);
  shell->addPoint(10, 60);
  box.addRingDirectly(shell);
  check("polyclip", Fmi::OGR::polyclip(box, shape), box.Intersection(&circle));
  check("polycut", Fmi::OGR::polycut(box, shape), box.Difference(&circle));

  // The crossing points of the parallel, compared in metres in the plane
  OGRLineString line;
  line.addPoint(10, 60);
  line.addPoint(30, 60);
  std::unique_ptr<OGRGeometry> clipped(Fmi::OGR::lineclip(line, shape));
  std::unique_ptr<OGRGeometry> expected(line.Intersection(&circle));
  const auto* got = dynamic_cast<const OGRLineString*>(clipped.get());
  const auto* ref = dynamic_cast<const OGRLineString*>(expected.get());
  if (ref == nullptr || ref->getNumPoints() < 2)
    TEST_FAILED("Reference failed to clip the parallel");
  if (got == nullptr || got->getNumPoints() < 2)
    errors += "\n\tlineclip: no single line in " +
              (clipped ? Fmi::OGR::exportToWkt(*clipped, 6) : std::string("null"));
  else
  {
    for (int end = 0; end < 2; end++)
    {
      OGRPoint p1;
      OGRPoint p2;
      got->getPoint(end == 0 ? 0 : got->getNumPoints() - 1, &p1);
      ref->getPoint(end == 0 ? 0 : ref->getNumPoints() - 1, &p2);
      double x1 = p1.getX(), y1 = p1.getY(), x2 = p2.getX(), y2 = p2.getY();
      to_ae->Transform(1, &x1, &y1);
      to_ae->Transform(1, &x2, &y2);
      const double dist = std::hypot(x1 - x2, y1 - y2);
      if (dist > 1e-3 * r)
        errors += "\n\tlineclip: crossing point " + std::to_string(end) + " off by " +
                  std::to_string(dist) + " m";
    }
  }

  std::unique_ptr<OGRGeometry> cut(Fmi::OGR::linecut(line, shape));
  std::unique_ptr<OGRGeometry> cutref(line.Difference(&circle));
  const double len = (cut ? RandomCircle::length(*cut) : 0);
  const double reflen = RandomCircle::length(*cutref);
  if (std::abs(len - reflen) > 1e-3 * r / 111000)
    errors += "\n\tlinecut: length " + std::to_string(len) + ", expected " +
              std::to_string(reflen);

  if (!errors.empty())
    TEST_FAILED(errors);
  TEST_PASSED();
}


// Clipping a polygon of many short edges with a sphere projects each vertex once and samples
// only the few edges near the circle: a wavy ring of 20000 vertices 300-700 km from the centre of
// a sphere of 500 km crosses the circle 10 times. Projecting three samples of every edge would
// make four projected points per vertex.

void polyclip_shape_sphere_projected_points()
{
  const double r = 500000;
  const int n = 20000;
  Fmi::Shape_sptr shape = std::make_shared<Fmi::Shape_sphere>(25, 60, r);

  OGRSpatialReference latlon;
  latlon.importFromEPSG(4326);
  latlon.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
  OGRSpatialReference ae;
  ae.SetAE(60, 25, 0, 0);
  ae.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
  std::unique_ptr<OGRCoordinateTransformation> to_latlon(
      OGRCreateCoordinateTransformation(&ae, &latlon));

  auto* ring = new OGRLinearRing;
  for (int i = 0; i < n; i++)
  {
    const double a = 2 * M_PI * i / n;
    const double rho = r + 200000 * sin(5 * a);
    double x = rho * cos(a);
    double y = rho * sin(a);
    to_latlon->Transform(1, &x, &y);
    ring->addPoint(x, y);
  }
  ring->closeRings();
  OGRPolygon polygon;
  polygon.addRingDirectly(ring);

  const auto before = Fmi::Shape_sphere::projectedPoints();
  std::unique_ptr<OGRGeometry> clipped(Fmi::OGR::polyclip(polygon, shape));
  const auto projected = Fmi::Shape_sphere::projectedPoints() - before;

  if (!clipped || clipped->IsEmpty())
    TEST_FAILED("The test is useless, the clipped polygon is empty");

  const std::size_t limit = n + n / 10;
  if (projected > limit)
    TEST_FAILED("Clipping a ring of " + std::to_string(n) + " vertices projected " +
                std::to_string(projected) + " points, expected at most " + std::to_string(limit));
  TEST_PASSED();
}

// polyclip/polycut with a sphere and a maximum segment length (degrees, the units of the
// longitude/latitude input and output): the segments of the arcs added along the sphere must
// be at most that long, the areas must agree with OGR Intersection/Difference in
// longitude/latitude against the circle as a 3600 vertex polygon projected back from the
// azimuthal equidistant plane. The 0.5 degree arcs of r 50 km are up to 0.008 degrees long.

void polyclip_shape_sphere_segment_length()
{
  const double r = 50000;
  const double limit = 0.002;
  Fmi::Shape_sptr shape = std::make_shared<Fmi::Shape_sphere>(25, 60, r);

  OGRSpatialReference latlon;
  latlon.importFromEPSG(4326);
  latlon.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
  OGRSpatialReference ae;
  ae.SetAE(60, 25, 0, 0);
  ae.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
  std::unique_ptr<OGRCoordinateTransformation> to_latlon(
      OGRCreateCoordinateTransformation(&ae, &latlon));

  auto* ring = new OGRLinearRing;
  for (int i = 0; i < 3600; i++)
  {
    double x = r * cos(2 * M_PI * i / 3600);
    double y = r * sin(2 * M_PI * i / 3600);
    to_latlon->Transform(1, &x, &y);
    ring->addPoint(x, y);
  }
  ring->closeRings();
  OGRPolygon circle;
  circle.addRingDirectly(ring);
  const double tolerance = 1e-4 * circle.get_Area();

  std::string errors;
  auto check = [&](const std::string& what,
                   const double box[4],
                   OGRGeometry* result,
                   const OGRGeometry* expected)
  {
    std::unique_ptr<OGRGeometry> got(result);
    std::unique_ptr<const OGRGeometry> ref(expected);
    const double a = (got ? RandomSlivers::area(*got) : 0);
    const double b = RandomSlivers::area(*ref);
    if (std::abs(a - b) > tolerance)
      errors += "\n\t" + what + ": area " + std::to_string(a) + ", expected " + std::to_string(b);
    if (!got)
      return;

    // The longest segment not on an edge of the input box (the intersections are on the edges
    // within the accuracy of following them in the projection, about 1e-6 of the radius)
    double longest = 0;
    std::string worst;
    auto on_edge = [&](double x1, double y1, double x2, double y2)
    {
      for (int i = 0; i < 2; i++)
      {
        const double x = box[2 * i], y = box[2 * i + 1];
        if ((std::abs(x1 - x) < 1e-5 && std::abs(x2 - x) < 1e-5) ||
            (std::abs(y1 - y) < 1e-5 && std::abs(y2 - y) < 1e-5))
          return true;
      }
      return false;
    };
    auto scan = [&](const OGRLinearRing* lr)
    {
      for (int i = 1, n = lr->getNumPoints(); i < n; i++)
      {
        const double x1 = lr->getX(i - 1), y1 = lr->getY(i - 1);
        const double x2 = lr->getX(i), y2 = lr->getY(i);
        if (!on_edge(x1, y1, x2, y2) && std::hypot(x2 - x1, y2 - y1) > longest)
        {
          longest = std::hypot(x2 - x1, y2 - y1);
          worst = fmt::format("{:.12f} {:.12f},{:.12f} {:.12f}", x1, y1, x2, y2);
        }
      }
    };
    auto scan_polygon = [&](const OGRPolygon* p)
    {
      scan(p->getExteriorRing());
      for (int i = 0, n = p->getNumInteriorRings(); i < n; i++)
        scan(p->getInteriorRing(i));
    };
    if (const auto* p = dynamic_cast<const OGRPolygon*>(got.get()))
      scan_polygon(p);
    else if (const auto* c = dynamic_cast<const OGRGeometryCollection*>(got.get()))
    {
      for (int i = 0, n = c->getNumGeometries(); i < n; i++)
        if (const auto* q = dynamic_cast<const OGRPolygon*>(c->getGeometryRef(i)))
          scan_polygon(q);
    }
    if (longest > limit)
      errors += "\n\t" + what + ": arc segment of " + std::to_string(longest) + " degrees (" +
                worst + "), limit " + std::to_string(limit);
  };

  // A box crossing the circle at 24.5E, and one containing the whole circle
  const double boxes[2][4] = {{24.5, 59, 27, 61}, {20, 55, 30, 65}};
  for (const auto& b : boxes)
  {
    OGRPolygon box;
    auto* shell = new OGRLinearRing;
    shell->addPoint(b[0], b[1]);
    shell->addPoint(b[0], b[3]);
    shell->addPoint(b[2], b[3]);
    shell->addPoint(b[2], b[1]);
    shell->addPoint(b[0], b[1]);
    box.addRingDirectly(shell);
    const std::string name = fmt::format("box {} {} {} {}", b[0], b[1], b[2], b[3]);
    check("polyclip " + name, b, Fmi::OGR::polyclip(box, shape, limit), box.Intersection(&circle));
    check("polycut " + name, b, Fmi::OGR::polycut(box, shape, limit), box.Difference(&circle));
  }

  if (!errors.empty())
    TEST_FAILED(errors);
  TEST_PASSED();
}
// ----------------------------------------------------------------------
// Large inputs for which the old searches of the polygon clippers were quadratic. The results
// are compared with what the polygons must become, the times are not tested.
// ----------------------------------------------------------------------

namespace LargeClips
{
OGRLinearRing* make_ring(std::initializer_list<std::pair<double, double>> pts)
{
  auto* ring = new OGRLinearRing;
  for (const auto& p : pts)
    ring->addPoint(p.first, p.second);
  return ring;
}

// An invalid exterior of k overlapping teeth: all enter the box 0..100 through its bottom
// edge at x=10..30 and leave it at x=60..80, hence the ends of the parts along the boundary
// are not interleaved with their starts
OGRPolygon teeth(int k)
{
  OGRPolygon poly;
  auto* ext = new OGRLinearRing;
  const double d = 20.0 / k;
  for (int i = 0; i < k; i++)
  {
    const double y = 40 + 40.0 * i / k;
    ext->addPoint(10 + i * d, -10);
    ext->addPoint(10 + i * d, y);
    ext->addPoint(60 + i * d, y);
    ext->addPoint(60 + i * d, -10 - 1.0 * i / k);
  }
  ext->addPoint(ext->getX(0), ext->getY(0));
  poly.addRingDirectly(ext);
  return poly;
}

// The number of polygons and their total area
void check_teeth(const std::string& name,
                 const OGRGeometry& output,
                 int k,
                 double area,
                 double tolerance = 1e-9)
{
  const auto* coll = dynamic_cast<const OGRGeometryCollection*>(&output);
  const int n = (coll != nullptr ? coll->getNumGeometries() : 0);
  if (n != k)
    TEST_FAILED(name + ": expected " + std::to_string(k) + " polygons, got " +
                std::to_string(n));
  const double result = RandomSlivers::area(output);
  if (std::abs(result - area) > tolerance * area)
    TEST_FAILED(name + ": expected area " + std::to_string(area) + ", got " +
                std::to_string(result));
}
// A square around the box 0..100 with k rectangular holes across the bottom edge of the box,
// 0.5*80/k wide and 2 high
OGRPolygon straddling_holes(int k)
{
  OGRPolygon poly;
  poly.addRingDirectly(make_ring({{-10, -10}, {110, -10}, {110, 110}, {-10, 110}, {-10, -10}}));
  const double d = 80.0 / k;
  for (int i = 0; i < k; i++)
  {
    const double x = 10 + i * d;
    const double w = 0.25 * d;
    poly.addRingDirectly(
        make_ring({{x - w, -1}, {x - w, 1}, {x + w, 1}, {x + w, -1}, {x - w, -1}}));
  }
  return poly;
}

// A square around the box 0..100 with k triangular holes touching the bottom edge of the box
// at their apex from the inside, 0.8*80/k wide and 1 high
OGRPolygon touching_holes(int k)
{
  OGRPolygon poly;
  poly.addRingDirectly(make_ring({{-10, -10}, {110, -10}, {110, 110}, {-10, 110}, {-10, -10}}));
  const double d = 80.0 / k;
  for (int i = 0; i < k; i++)
  {
    const double x = 10 + i * d;
    const double w = 0.4 * d;
    poly.addRingDirectly(make_ring({{x, 0}, {x - w, 1}, {x + w, 1}, {x, 0}}));
  }
  return poly;
}

// Add n-1 points between the last point of the ring and (x,y), then (x,y)
void line_to(OGRLinearRing* ring, double x, double y, int n)
{
  const double x0 = ring->getX(ring->getNumPoints() - 1);
  const double y0 = ring->getY(ring->getNumPoints() - 1);
  for (int i = 1; i <= n; i++)
    ring->addPoint(x0 + (x - x0) * i / n, y0 + (y - y0) * i / n);
}

// A comb of k teeth across the bottom edge of the box 0..100, connected below it. Each tooth
// is 0.6*100/k wide and has three holes: a square inside it, a triangle touching its left
// edge at a vertex of the edge and a triangle touching it between its vertices. The edges of
// the teeth have a vertex at every unit of y.
OGRPolygon comb(int k)
{
  OGRPolygon poly;
  auto* ext = new OGRLinearRing;
  const double w = 100.0 / k;
  ext->addPoint(-5, -20);
  ext->addPoint(105, -20);
  for (int i = k - 1; i >= 0; i--)
  {
    const double left = i * w + 0.1 * w;
    const double right = i * w + 0.7 * w;
    ext->addPoint(right, -10);
    line_to(ext, right, 60, 70);
    ext->addPoint(left, 60);
    line_to(ext, left, -10, 70);
  }
  ext->addPoint(-5, -10);
  ext->addPoint(-5, -20);
  poly.addRingDirectly(ext);
  for (int i = 0; i < k; i++)
  {
    const double left = i * w + 0.1 * w;
    const double u = 0.1 * w;
    poly.addRingDirectly(make_ring(
        {{left + u, 30}, {left + 2 * u, 30}, {left + 2 * u, 31}, {left + u, 31}, {left + u, 30}}));
    poly.addRingDirectly(make_ring({{left, 10}, {left + u, 10.5}, {left + u, 9.5}, {left, 10}}));
    poly.addRingDirectly(make_ring({{left, 20.5}, {left + u, 21}, {left + u, 20}, {left, 20.5}}));
  }
  return poly;
}

// The circle as a polygon of 3600 vertices for the general overlay
OGRPolygon circle_polygon(double x, double y, double r)
{
  auto* ring = new OGRLinearRing;
  for (int i = 0; i < 3600; i++)
  {
    const double a = 2 * M_PI * i / 3600;
    ring->addPoint(x + r * std::cos(a), y + r * std::sin(a));
  }
  ring->addPoint(ring->getX(0), ring->getY(0));
  OGRPolygon poly;
  poly.addRingDirectly(ring);
  return poly;
}

// The box 0..100 as a polygon for the general overlay
OGRPolygon box_polygon()
{
  OGRPolygon poly;
  poly.addRingDirectly(make_ring({{0, 0}, {100, 0}, {100, 100}, {0, 100}, {0, 0}}));
  return poly;
}

// The area of the general GEOS overlay, OGRGeometry::Intersection or Difference
double overlay_area(const OGRGeometry& input, const OGRGeometry& shape, bool keep_inside)
{
  std::unique_ptr<OGRGeometry> result(keep_inside ? input.Intersection(&shape)
                                                  : input.Difference(&shape));
  return RandomSlivers::area(*result);
}

void check_area(const std::string& name, const OGRGeometry& output, double area, double tolerance)
{
  const double result = RandomSlivers::area(output);
  if (std::abs(result - area) > tolerance)
    TEST_FAILED(name + ": expected area " + fmt::format("{:.17g}", area) + ", got " +
                fmt::format("{:.17g}", result));
}

}  // namespace LargeClips

// 2 x 40000 part ends: about 3 s with the old search for the next free start
void polyclip_rect_many_teeth()
{
  const int k = 40000;
  const auto input = LargeClips::teeth(k);
  Fmi::Box box(0, 0, 100, 100, 100, 100);
  std::unique_ptr<OGRGeometry> output(Fmi::OGR::polyclip(input, box));
  // The parts of the teeth are connected one by one: each becomes the rectangle 50 wide and
  // 40...80 high inside the box
  LargeClips::check_teeth("polyclip", *output, k, 3000.0 * k - 1000);
  TEST_PASSED();
}

// The same teeth clipped with a circle: the parts are connected along the circle as before,
// pinned with the result of the old search for the next start since the input is invalid.
// 2 x 80000 part ends: about 2.7 s with the old search.
void polyclip_circle_many_teeth()
{
  const int k = 80000;
  const auto input = LargeClips::teeth(k);
  Fmi::Shape_sptr circle = std::make_shared<Fmi::Shape_circle>(50, 50, 50);
  std::unique_ptr<OGRGeometry> output(Fmi::OGR::polyclip(input, circle));
  LargeClips::check_teeth("polyclip", *output, k - 1, 228163467.7, 1e-8);
  TEST_PASSED();
}

// 100000 holes across the edge of the box are connected into one ring along the boundary,
// whose parts come from 100001 rings of the polygon: about 3 s with the old search for the
// envelope of each ring
void polyclip_rect_many_holes_across_edge()
{
  const int k = 100000;
  const auto input = LargeClips::straddling_holes(k);
  Fmi::Box box(0, 0, 100, 100, 100, 100);
  std::unique_ptr<OGRGeometry> output(Fmi::OGR::polyclip(input, box));
  const auto* poly = dynamic_cast<const OGRPolygon*>(output.get());
  if (poly == nullptr || poly->getNumInteriorRings() != 0)
    TEST_FAILED("Expected a polygon without holes, got " +
                std::string(output->getGeometryName()));
  LargeClips::check_area("polyclip", *output, 9960, 1e-9);
  LargeClips::check_area("polyclip versus OGRGeometry::Intersection",
                         *output,
                         LargeClips::overlay_area(input, LargeClips::box_polygon(), true),
                         1e-9);
  TEST_PASSED();
}

// 100000 holes touching the edge of the box: the ring connected along the boundary passes
// through each touching point twice and is split there: about 2.4 s with the old search for
// the split points
void polyclip_rect_many_holes_touching_edge()
{
  const int k = 100000;
  const auto input = LargeClips::touching_holes(k);
  Fmi::Box box(0, 0, 100, 100, 100, 100);
  std::unique_ptr<OGRGeometry> output(Fmi::OGR::polyclip(input, box));
  const auto* poly = dynamic_cast<const OGRPolygon*>(output.get());
  if (poly == nullptr || poly->getNumInteriorRings() != k)
    TEST_FAILED("Expected a polygon with " + std::to_string(k) + " holes, got " +
                std::string(output->getGeometryName()));
  LargeClips::check_area("polyclip", *output, 9968, 1e-6);
  LargeClips::check_area("polyclip versus OGRGeometry::Intersection",
                         *output,
                         LargeClips::overlay_area(input, LargeClips::box_polygon(), true),
                         1e-9);
  TEST_PASSED();
}

// A comb of 4000 teeth clipped into 4000 polygons with 3 holes each, two of which touch the
// exterior: about 3 s with the old assignment of the holes, which tested every hole against
// the exteriors in turn with OGRLinearRing::isPointOnRingBoundary and isPointInRing
void polyclip_many_polygons_with_holes()
{
  const int k = 4000;
  const auto input = LargeClips::comb(k);

  Fmi::Box box(0, 0, 100, 100, 100, 100);
  std::unique_ptr<OGRGeometry> output(Fmi::OGR::polyclip(input, box));
  const auto* coll = dynamic_cast<const OGRGeometryCollection*>(output.get());
  if (coll == nullptr || coll->getNumGeometries() != k)
    TEST_FAILED("Expected " + std::to_string(k) + " polygons from the box");
  for (const auto* part : *coll)
  {
    const auto* poly = dynamic_cast<const OGRPolygon*>(part);
    if (poly == nullptr || poly->getNumInteriorRings() != 3)
      TEST_FAILED("Expected 3 holes in each polygon, got " + Fmi::OGR::exportToWkt(*part));
  }
  // Each tooth: 0.6*w*60 minus the holes 0.1*w, 0.05*w and 0.05*w with w=100/k
  LargeClips::check_area("polyclip box", *output, 3580, 1e-8);
  LargeClips::check_area("polyclip box versus OGRGeometry::Intersection",
                         *output,
                         LargeClips::overlay_area(input, LargeClips::box_polygon(), true),
                         1e-8);

  // The circle cuts the teeth into more polygons, some of which have holes
  Fmi::Shape_sptr circle = std::make_shared<Fmi::Shape_circle>(50, 50, 50);
  output.reset(Fmi::OGR::polyclip(input, circle));
  const auto reference = LargeClips::circle_polygon(50, 50, 50);
  int holes = 0;
  coll = dynamic_cast<const OGRGeometryCollection*>(output.get());
  if (coll != nullptr)
    for (const auto* part : *coll)
      holes += dynamic_cast<const OGRPolygon*>(part)->getNumInteriorRings();
  std::unique_ptr<OGRGeometry> intersection(input.Intersection(&reference));
  int expected_holes = 0;
  if (const auto* refcoll = dynamic_cast<const OGRGeometryCollection*>(intersection.get()))
    for (const auto* part : *refcoll)
      expected_holes += dynamic_cast<const OGRPolygon*>(part)->getNumInteriorRings();
  if (holes != expected_holes)
    TEST_FAILED("Expected " + std::to_string(expected_holes) + " holes in the circle, got " +
                std::to_string(holes));
  // The circle is approximated with 1 degree arcs in the result
  LargeClips::check_area("polyclip circle versus OGRGeometry::Intersection",
                         *output,
                         RandomSlivers::area(*intersection),
                         1e-4 * M_PI * 50 * 50);
  TEST_PASSED();
}

// Test driver
class tests : public tframe::tests
{
  // Overridden message separator
  virtual const char* error_message_prefix() const { return "\n\t"; }
  // Main test suite
  void test()
  {
#if 1
    TEST(lineclip);
    TEST(polyclip);
    TEST(polyclip_segmentation);
    TEST(polyclip_case_hirlam);
    TEST(polyclip_spike);
    TEST(polyclip_robustness);
    TEST(polyclip_randomized);
    TEST(polycut_randomized);
    TEST(lineclip_randomized);
    TEST(linecut_randomized);
    TEST(clip_corner_cases);
    TEST(clip_outside_box);
    TEST(linecut);
    TEST(polycut);
    TEST(polycut_shape_multiple_touches);
    TEST(linecut_shape_rect);
    TEST(polycut_shape_rect);
    TEST(polycut_shape_rect_touching_hole);
    TEST(polycut_shape_rect_touching_corner_and_edge);
    TEST(polycut_shape_rect_corners);
    TEST(polycut_box_corners);
    TEST(polyclip_lattice_randomized);
    TEST(polycut_lattice_randomized);
    TEST(polyclip_shape_rect_randomized);
    TEST(polycut_shape_rect_randomized);
    TEST(polyclip_shape_rect_randomized_segmented);
    TEST(polycut_shape_rect_randomized_segmented);
    TEST(polycut_shape_rect_segmented);
    TEST(polyclip_shape_rect_slivers);
    TEST(polycut_shape_rect_slivers);
    TEST(polyclip_shape_rect_spike);
    TEST(polyclip_shape_circle_accuracy);
    TEST(polyclip_shape_circle_randomized);
    TEST(polycut_shape_circle_randomized);
    TEST(polyclip_shape_sphere_randomized);
    TEST(polycut_shape_sphere_randomized);
    TEST(lineclip_shape_circle_randomized);
    TEST(polyclip_shape_sphere_long_edges);
    TEST(polyclip_shape_sphere_segment_length);
    TEST(polyclip_shape_sphere_projected_points);
    TEST(exportToSvg_wiki_examples);
    TEST(exportToWkt_spatialreference);
    TEST(exportToSvg_precision);
    TEST(exportToProj);
    TEST(expand_geometry);
    TEST(expand_geometry_radius_limits);
    TEST(despeckle);
    TEST(despeckle_geography);
    TEST(construct_geometry);
    TEST(despeckle_empty);
    TEST(polyclip_box_boundary);
    TEST(polyclip_edge_through_corner_scaled);
    TEST(polyclip_hole_through_edge_at_vertices);
    TEST(polyclip_rect_many_teeth);
    TEST(polyclip_circle_many_teeth);
    TEST(polyclip_rect_many_holes_across_edge);
    TEST(polyclip_rect_many_holes_touching_edge);
    TEST(polyclip_many_polygons_with_holes);
    TEST(grid_north_wgs84);
    TEST(grid_north_epsg_4326);
    TEST(grid_north_epsga_4326);
    TEST(grid_north_epsg_3035);
    TEST(grid_north_epsg_3034);
    TEST(grid_north_smartmet_editor);
    TEST(grid_north_rotlatlon_proj);
    TEST(grid_north_rotlatlon_wkt);
#endif
  }

};  // class tests

}  // namespace Tests

int main(void)
{
  // Clear the SpatialReference/PROJ-backed caches before unordered static
  // destruction at exit (otherwise double-frees with some GDAL/PROJ versions).
  Fmi::StaticCleanup::AtExit cleanup;
  cout << endl << "OGR tester" << endl << "==========" << endl;
  Tests::tests t;
  return t.run();
}
